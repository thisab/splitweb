"""The synthetic server's connection-end test pages (D8.2): test.invalid/end closes gracefully right
after the whole document, end-later 1 s after it, and reset resets the connection 1 s after it
(no FIN first). The client tests of the connection lifecycle rely on these sequences."""
import os
import socket
import sys
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_session_images import Client, Server, P  # noqa: E402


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


if __name__ == "__main__":
    unittest.main()
