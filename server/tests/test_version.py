"""Protocol 0.5 handshake through the shared server core (D-114), with the synthetic server:
exact version match with a readable refusal (a 0.3 client is its 8-byte preamble), HELLO
right after the preamble, only implemented features enabled, the HELLO rules of PROTOCOL.md
5.1, 5.9 and 5.10, and the LIMITS relations of 5.6 (fatal UNSUPPORTED_CAPABILITY).
No Chromium. Run from server/."""
import os
import socket
import struct
import subprocess
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, "refclient"))

from splitweb import protocol as P  # noqa: E402

BASIC = [P.encode_tlv(P.T_VIEWPORT, {"width": 640, "height": 400}),
         P.encode_tlv(P.T_PIXEL_FORMATS, {"formats": [P.RGB555]}),
         P.encode_tlv(P.T_CHARSETS, {"charsets": [1]}),
         P.encode_tlv(P.T_LIMITS, {"max_message": 65536, "document_budget": 0, "max_images": 64,
                                   "image_budget": 1 << 20, "decode_reserve": 1 << 18,
                                   "max_encoded": 3 << 18, "max_decoded": 1 << 20})]


def limits(**kw):
    v = {"max_message": 65536, "document_budget": 0, "max_images": 64, "image_budget": 1 << 20,
         "decode_reserve": 1 << 18, "max_encoded": 3 << 18, "max_decoded": 1 << 20}
    v.update(kw)
    return P.encode_tlv(P.T_LIMITS, v)


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class VersionTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.port = free_port()
        cls.srv = subprocess.Popen([sys.executable, os.path.join(ROOT, "tools", "synthetic", "server.py"),
                                    "--plaintext", "--port", str(cls.port)],
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        line = ""
        while "listening" not in line:
            line = cls.srv.stdout.readline()
            if not line and cls.srv.poll() is not None:
                raise RuntimeError("the synthetic server exited before listening")

    @classmethod
    def tearDownClass(cls):
        cls.srv.terminate()
        cls.srv.wait(10)
        cls.srv.stdout.close()

    def exchange(self, data):
        """Sends data at once; returns everything the server sends until it closes or
        HELLO_ACK has arrived."""
        s = socket.create_connection(("127.0.0.1", self.port), timeout=10)
        try:
            s.sendall(data)
            got = b""
            while True:
                b = s.recv(65536)
                if not b:
                    return got
                got += b
                if len(got) > 8 and got[6:8] == b"\0\0":
                    d = P.StreamDecoder(P.Session("s2c", preamble=True))
                    frames = d.feed(got)
                    if any(f.op == P.HELLO_ACK for f in frames):
                        return got
        finally:
            s.close()

    def hello(self, *extra, features=None):
        tl = list(BASIC) + list(extra)
        if features is not None:
            tl.append(P.encode_tlv(P.T_FEATURES, {"features": features}))
        return P.encode_frame({"op": P.HELLO, "tlvs": tl})

    def frames(self, got, offered=None):
        d = P.StreamDecoder(P.Session("s2c", preamble=True, offered=offered))
        frames = d.feed(got)
        return d.pre, frames

    def test_other_versions_refused_with_reason(self):
        for major, minor in ((1, 1), (1, 0), (0, 1), (0, 2), (0, 3), (0, 4), (0, 6), (0, 0), (2, 1)):
            with self.subTest(version=(major, minor)):
                # a client of another version: its preamble (a 0.3 client is emulated by its
                # 8-byte preamble, D-114), then whatever it sends; never parsed by the server
                got = self.exchange(P.client_preamble(major, minor) + self.hello(features=[6, 7]))
                self.assertEqual(got[:8], P.server_preamble(1)[:8])     # 0.5, VERSION_UNSUPPORTED
                n = struct.unpack_from("<H", got, 8)[0]
                self.assertEqual(got[10:10 + n].decode(),
                                 f"client {major}.{minor} not supported; server speaks 0.5")
                self.assertEqual(len(got), 10 + n)                       # nothing more

    def test_hello_with_the_preamble_enables_implemented_features_only(self):
        offered = [1, 2, 3, 7, 8, 9, 10, 11, 12, 0x8003]
        got = self.exchange(P.client_preamble() + self.hello(features=offered))
        pre, frames = self.frames(got, offered)
        self.assertEqual((pre["major"], pre["minor"], pre["status"]), (0, 5, 0))
        ack = frames[0]
        self.assertEqual((ack.op, ack.problems), (P.HELLO_ACK, []))
        feats = [e for e in ack.msg["tlvs"] if e["type"] == P.T_FEATURES][0]
        # the synthetic server implements masks (9, 10) and both codecs (11, 12); not 1
        self.assertEqual(P.parse_tlv(P.T_FEATURES, feats["raw"])[0]["features"],
                         [2, 3, 7, 8, 9, 10, 11, 12])

    def test_limits_relations_are_unsupported_capability(self):
        """PROTOCOL.md 5.6: values that break a relation get a fatal UNSUPPORTED_CAPABILITY,
        before HELLO_ACK; A = 0 and R = A are valid."""
        cases = [
            (limits(max_images=0), "max_images is 0"),
            (limits(image_budget=1000, decode_reserve=1001, max_encoded=0, max_decoded=1000),
             "decode_reserve 1001 above image_budget 1000"),
            (limits(image_budget=1000, decode_reserve=100, max_encoded=901, max_decoded=1000),
             "max_encoded 901 above image_budget - decode_reserve 900"),
            (limits(image_budget=1000, decode_reserve=100, max_encoded=900, max_decoded=1001),
             "max_decoded 1001 above image_budget 1000"),
        ]
        for lim, why in cases:
            with self.subTest(why=why):
                got = self.exchange(P.client_preamble() + P.encode_frame(
                    {"op": P.HELLO, "tlvs": BASIC[:3] + [lim]}))
                _, frames = self.frames(got)
                self.assertEqual([f.op for f in frames], [P.ERROR])
                err = frames[0].msg
                self.assertEqual((err["code"], err["fatal"]), (3, 1))
                self.assertIn(why, err["message"].decode())
                self.assertEqual(frames[0].problems, [])   # §6.4: a valid end before HELLO_ACK
        for lim in (limits(image_budget=0, decode_reserve=0, max_encoded=0, max_decoded=0),
                    limits(image_budget=5000, decode_reserve=5000, max_encoded=0, max_decoded=5000)):
            got = self.exchange(P.client_preamble() + P.encode_frame({"op": P.HELLO, "tlvs": BASIC[:3] + [lim]}))
            _, frames = self.frames(got)
            self.assertEqual([f.op for f in frames], [P.HELLO_ACK])

    def test_hello_rules_are_violations(self):
        feats = lambda *ids: P.encode_tlv(P.T_FEATURES, {"features": list(ids)})
        peer = P.encode_tlv(P.T_PEER_INFO, {"name": b"t", "platform": b"t"})
        cases = [
            (BASIC + [feats(2, 6)], "feature 6 is reserved"),
            (BASIC + [feats(2, 2)], "feature STICKY_LAYERS listed twice"),
            (BASIC + [feats(10)], "feature MASKS_2BPP without MASKS, which it requires"),
            (BASIC + [dict(peer, raw=peer["raw"] + b"XY")], "TLV PEER_INFO has 2 bytes after its fields"),
            (BASIC + [{"type": 0x0042, "raw": b"x"}], "TLV type 0x0042 is not defined"),
            ([BASIC[0], P.encode_tlv(P.T_PIXEL_FORMATS, {"formats": [P.RGB555, 8]})] + BASIC[2:],
             "pixel format MASK1 is coverage, not a pixel format"),
        ]
        for tl, why in cases:
            with self.subTest(why=why):
                got = self.exchange(P.client_preamble() + P.encode_frame({"op": P.HELLO, "tlvs": tl}))
                _, frames = self.frames(got)
                err = [f for f in frames if f.op == P.ERROR]
                self.assertEqual(len(err), 1, [hex(f.op) for f in frames])
                self.assertEqual((err[0].msg["code"], err[0].msg["fatal"]), (1, 1))
                self.assertIn(why, err[0].msg["message"].decode())
                self.assertEqual(err[0].problems, [])      # §7.1: a valid end before HELLO_ACK

    def test_platform_and_experimental_content_is_accepted(self):
        got = self.exchange(P.client_preamble()
                            + self.hello({"type": 0x7001, "raw": b"\5"}, {"type": 0x8001, "raw": b""},
                                         features=[2, 0x7002])
                            + struct.pack("<IH", 2, 0xF00D) + b"ab")
        _, frames = self.frames(got, [2, 0x7002])
        self.assertEqual([f.op for f in frames], [P.HELLO_ACK])
        self.assertEqual(frames[0].problems, [])


class RefuseCloseTest(unittest.TestCase):
    """The drain after a refusal (swcore.session.refuse_close): an absolute deadline,
    bounded reads, an immediate end at EOF, and no effect on other threads."""

    def setUp(self):
        sys.path.insert(0, os.path.join(ROOT, "server"))
        from swcore.session import refuse_close
        self.refuse_close = refuse_close
        self.a, self.b = socket.socketpair()

    def tearDown(self):
        self.a.close()
        self.b.close()

    def timed(self, **kw):
        import time
        t0 = time.monotonic()
        self.refuse_close(self.a, **kw)
        return time.monotonic() - t0

    def test_eof_ends_at_once(self):
        self.b.sendall(b"HELLO" * 100)
        self.b.shutdown(socket.SHUT_WR)
        self.assertLess(self.timed(seconds=2.0), 0.2)
        self.assertEqual(self.b.recv(10), b"")          # the server's side is shut down

    def test_absolute_deadline_with_a_trickling_client(self):
        import threading
        import time
        stop = threading.Event()

        def trickle():                                  # a byte every 50 ms, never closing
            while not stop.is_set():
                try:
                    self.b.send(b"x")
                except OSError:
                    return
                time.sleep(0.05)
        t = threading.Thread(target=trickle)
        t.start()
        try:
            took = self.timed(seconds=0.5)
        finally:
            stop.set()
            t.join()
        self.assertGreaterEqual(took, 0.45)
        self.assertLess(took, 0.8)

    def test_byte_limit(self):
        self.b.setblocking(False)
        sent = 0
        try:
            while sent < 300000:
                sent += self.b.send(b"y" * 65536)
        except BlockingIOError:
            pass
        self.assertLess(self.timed(seconds=2.0, limit=4096), 0.2)   # stops at the limit, not at EOF

    def test_other_threads_continue(self):
        import threading
        ticks = []
        stop = threading.Event()

        def other():
            while not stop.is_set():
                ticks.append(1)
                stop.wait(0.01)
        t = threading.Thread(target=other)
        t.start()
        self.timed(seconds=0.3)                         # nothing sent, nothing closed: the full wait
        stop.set()
        t.join()
        self.assertGreater(len(ticks), 10)


if __name__ == "__main__":
    unittest.main()
