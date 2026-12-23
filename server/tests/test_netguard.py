"""Network guard tests: the policy alone, then Chromium behind the guard (D-092).

Run from the repository root: .venv/bin/python -m unittest discover -s server/tests -t server
The Chromium tests need the sandbox to work on this host (server/check_sandbox.py) and
must not run under a virtual-memory limit (ulimit -v).
"""
import http.server
import os
import socket
import sys
import threading
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from browsing.netguard import Policy, Refused, address_allowed  # noqa: E402

REFUSED = ["127.0.0.1", "10.1.2.3", "172.16.0.1", "192.168.1.1", "169.254.169.254",
           "100.64.0.1", "0.0.0.0", "224.0.0.1", "255.255.255.255", "192.0.2.1", "::1",
           "fe80::1", "fc00::1", "::ffff:127.0.0.1", "::ffff:10.0.0.1", "ff02::1", "::"]
ALLOWED = ["8.8.8.8", "93.184.216.34", "2606:4700::1111"]


def fake_resolver(table):
    def resolve(host, port, type=0):
        if host not in table:
            raise socket.gaierror("unknown")
        return [(0, type, 0, "", (ip, port)) for ip in table[host]]
    return resolve


class PolicyTest(unittest.TestCase):
    def test_addresses(self):
        for ip in REFUSED:
            self.assertFalse(address_allowed(ip), ip)
        for ip in ALLOWED:
            self.assertTrue(address_allowed(ip), ip)

    def test_addresses_that_carry_another(self):
        for ip in ("64:ff9b::a00:1", "64:ff9b::7f00:1", "64:ff9b:1::808:808", "2002:a00:1::1", "2002:808:808::1", "2001::1",
                   "::10.0.0.1", "::127.0.0.1", "::ffff:0:a00:1", "::ffff:10.0.0.1"):
            self.assertFalse(address_allowed(ip), ip)
        self.assertTrue(address_allowed("64:ff9b::808:808"))

    def test_ranges_that_are_not_global_unicast(self):
        for ip in ("fec0::1", "100::1", "100:0:0:1::1", "5f00::1", "4000::1", "3fff::1", "2001:db8::1", "192.0.0.9", "192.0.0.200"):
            self.assertFalse(address_allowed(ip), ip)

    def test_destination(self):
        r = fake_resolver({"pub": ["8.8.8.8"], "loop": ["127.0.0.1"], "mixed": ["10.0.0.1", "8.8.4.4"],
                           "rebind": ["::ffff:192.168.0.1"], "lh": ["127.0.0.1", "::1"]})
        p = Policy()
        self.assertEqual(p.destination("pub", 443, r), ("8.8.8.8", 443))
        self.assertEqual(p.destination("mixed", 80, r), ("8.8.4.4", 80))
        for h in ("loop", "rebind", "lh", "nosuch", ""):
            with self.assertRaises(Refused):
                p.destination(h, 80, r)
        t = Policy([("127.0.0.1", 5000)])
        self.assertEqual(t.destination("lh", 5000, r), ("127.0.0.1", 5000))
        with self.assertRaises(Refused):
            t.destination("lh", 5001, r)
        with self.assertRaises(Refused):
            t.destination("[::1]", 5000)


class Trap:
    """Listens on loopback (IPv4 and IPv6) and counts every connection made to it."""

    def __init__(self):
        self.count = 0
        self.s4 = socket.create_server(("127.0.0.1", 0))
        self.port = self.s4.getsockname()[1]
        self.socks = [self.s4]
        try:
            self.socks.append(socket.create_server(("::1", self.port), family=socket.AF_INET6))
        except OSError:
            pass
        for s in self.socks:
            threading.Thread(target=self.run, args=(s,), daemon=True).start()

    def run(self, s):
        while True:
            try:
                c, _ = s.accept()
            except OSError:
                return
            self.count += 1
            c.close()

    def close(self):
        for s in self.socks:
            s.close()


def origin_server(trap_port):
    """The test page on an explicit test origin; everything it references is refused."""
    t = trap_port
    page = f"""<!DOCTYPE html><title>guard test</title><p>guard test page</p>
<img src="http://127.0.0.1:{t}/img"><img src="http://localhost:{t}/lh">
<img src="http://[::1]:{t}/v6"><img src="http://10.0.0.1:{t}/priv">
<img src="http://169.254.169.254/meta"><img src="https://127.0.0.1:{t}/tls">
<img src="/redirect"><iframe src="http://127.0.0.1:{t}/frame"></iframe>
<script>
fetch("http://127.0.0.1:{t}/fetch").catch(() => 0);
fetch("http://localhost:{t}/fetch2", {{mode: "no-cors"}}).catch(() => 0);
try {{ new WebSocket("ws://127.0.0.1:{t}/ws"); }} catch (e) {{}}
navigator.sendBeacon && navigator.sendBeacon("http://127.0.0.1:{t}/beacon", "x");
</script>"""

    class H(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path == "/redirect":
                self.send_response(302)
                self.send_header("Location", f"http://127.0.0.1:{t}/redirected")
                self.end_headers()
                return
            body = page.encode()
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *a):
            pass

    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


class ChromiumGuardTest(unittest.TestCase):
    def test_chromium_behind_guard(self):
        from browsing.chromium import Browser
        trap = Trap()
        srv = origin_server(trap.port)
        port = srv.server_address[1]
        b = Browser(Policy([("127.0.0.1", port)]), 640, 480)
        try:
            self.assertTrue(b.check_sandbox(), "renderers not sandboxed")
            r = b.page.goto(f"http://127.0.0.1:{port}/", wait_until="load", timeout=30000)
            self.assertEqual(r.status, 200)
            self.assertIn("guard test page", b.page.content())
            time.sleep(2)       # let fetch, WebSocket and the beacon go out
            r = b.page.goto(f"http://127.0.0.1:{trap.port}/direct", timeout=30000)
            self.assertEqual(r.status, 403)
            with self.assertRaises(Exception):
                b.page.goto(f"https://localhost:{trap.port}/", timeout=30000)
            ev = b.guard.take()
            if os.environ.get("SW_VERBOSE"):
                print(*ev, sep="\n")
            refused = [t for k, t in ev if k == "refused"]
            self.assertTrue(any("/redirected" in t for t in refused), refused)
            for what in ("/img", "/lh", "/v6", "/priv", "169.254.169.254", "/frame",
                         "/fetch", "/direct", "CONNECT 127.0.0.1"):
                self.assertTrue(any(what in t for t in refused), (what, refused))
            self.assertEqual(trap.count, 0, "a refused destination was reached")
        finally:
            alive = b.close()
            srv.shutdown()
            trap.close()
        self.assertEqual(alive, [], "browser processes left after close")

    def test_webrtc_sends_nothing_around_the_guard(self):
        """D-236: STUN and TURN servers named by a page are not contacted over UDP."""
        from browsing.chromium import Browser
        udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.addCleanup(udp.close)
        udp.bind(("127.0.0.1", 0))
        udp.setblocking(False)
        b = Browser(Policy(), 640, 480)
        try:
            state = b.page.evaluate("""async port => {
              const c = new RTCPeerConnection({iceServers: [{urls: `stun:127.0.0.1:${port}`},
                {urls: `turn:127.0.0.1:${port}?transport=udp`, username: 'a', credential: 'b'}]});
              c.createDataChannel('x');
              await c.setLocalDescription(await c.createOffer());
              await new Promise(r => { c.onicegatheringstatechange = () => c.iceGatheringState == 'complete' && r();
                                       setTimeout(r, 2500) });
              return c.localDescription.type }""", udp.getsockname()[1])
            self.assertEqual(state, "offer")        # WebRTC itself ran
            with self.assertRaises(BlockingIOError):
                udp.recvfrom(2048)
        finally:
            self.assertEqual(b.close(), [])


if __name__ == "__main__":
    unittest.main()
