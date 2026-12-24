"""The synthetic server's connection-end test pages (D8.2): test.invalid/end closes gracefully right
after the whole document, end-later 1 s after it, and reset resets the connection 1 s after it
(no FIN first). The client tests of the connection lifecycle rely on these sequences."""
import os
import socket
import sys
import threading
import time
import unittest
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_session_images import Client, Server, P  # noqa: E402
from swcore import session  # noqa: E402


class ConnectionEnd(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.srv = Server()

    @classmethod
    def tearDownClass(cls):
        log = cls.srv.stop()
        assert "internal error" not in log, log[-3000:]

    def end_after(self, url):
        """The document arrives whole; then (seconds until the end, 'fin' or 'reset')."""
        c = Client(self.srv.port)
        c.s.sendall(P.encode_frame({"op": P.NAVIGATE, "url": url.encode("cp1252")}))
        f = c.until({P.END_DOCUMENT, P.ERROR})
        self.assertEqual(f.op, P.END_DOCUMENT)
        self.assertEqual(c.problems, [])
        t0 = time.monotonic()
        c.s.settimeout(10)
        try:
            while True:
                b = c.s.recv(65536)
                if not b:
                    how = "fin"
                    break
        except ConnectionResetError:
            how = "reset"
        dt = time.monotonic() - t0
        c.s.close()
        return dt, how

    def test_end(self):
        dt, how = self.end_after("http://test.invalid/end")
        self.assertEqual(how, "fin")
        self.assertLess(dt, 0.5)

    def test_end_later(self):
        dt, how = self.end_after("http://test.invalid/end-later")
        self.assertEqual(how, "fin")
        self.assertGreater(dt, 0.7)

    def test_reset(self):
        dt, how = self.end_after("http://test.invalid/reset")
        self.assertEqual(how, "reset")
        self.assertGreater(dt, 0.7)

    def test_other_pages_stay_open(self):
        c = Client(self.srv.port)
        c.go("http://scene.invalid/page")
        c.s.settimeout(1.5)
        with self.assertRaises(socket.timeout):
            c.s.recv(65536)
        c.s.close()


class ComingBack(unittest.TestCase):
    """One place (D-258): the next client waits for a session that is closing, not for one that goes on."""

    def setUp(self):
        test = self
        self.started = []

        class Session:
            def __init__(self, sock, sid, args):
                self.sock = sock

            def run(self):
                test.started.append(time.monotonic())
                self.sock.recv(8, socket.MSG_WAITALL)
                self.sock.sendall(b"ok")
                self.sock.recv(1)               # until the client goes

            def close(self):
                time.sleep(test.closing_s)
        self.closing_s = 0.0
        self.srv = session.Server(("127.0.0.1", 0), session.Handler)
        self.srv.args, self.srv.session_class = SimpleNamespace(max_sessions=1), Session
        self.srv.lock, self.srv.count, self.srv.live, self.srv.closing = threading.Lock(), 0, 0, 0
        self.srv.place = threading.Condition(self.srv.lock)
        t = threading.Thread(target=self.srv.serve_forever, args=(0.05,), daemon=True)
        t.start()
        self.addCleanup(self.srv.server_close)
        self.addCleanup(self.srv.shutdown)
        quiet = patch.object(session, "log")
        quiet.start()
        self.addCleanup(quiet.stop)

    def connect(self):
        c = socket.create_connection(self.srv.server_address, timeout=10)
        self.addCleanup(c.close)
        c.sendall(b"12345678")
        return c

    def test_at_once_after_the_last_one(self):
        self.closing_s = 1.0
        a = self.connect()
        self.assertEqual(a.recv(2), b"ok")
        a.close()
        t = time.monotonic()
        self.assertEqual(self.connect().recv(2), b"ok")
        self.assertGreater(time.monotonic() - t, 0.9)

    def test_place_taken(self):
        a = self.connect()
        self.assertEqual(a.recv(2), b"ok")
        t = time.monotonic()
        self.assertIn(b"too many sessions", self.connect().recv(100))
        self.assertLess(time.monotonic() - t, 2)
        self.srv.args.max_sessions = 0
        t = time.monotonic()
        self.assertIn(b"too many sessions", self.connect().recv(100))
        self.assertLess(time.monotonic() - t, 0.4)
        self.assertEqual(len(self.started), 1)


if __name__ == "__main__":
    unittest.main()
