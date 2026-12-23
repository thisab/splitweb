"""Network guard tests: the policy alone, then Chromium behind the guard (D-092).

Run from the repository root: .venv/bin/python -m unittest discover -s server/tests -t server
The Chromium tests need the sandbox to work on this host (server/check_sandbox.py) and
must not run under a virtual-memory limit (ulimit -v).
"""
import http.server
import ipaddress
import os
import socket
import struct
import sys
import threading
import time
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from browsing import netguard  # noqa: E402
from browsing.netguard import Policy, Refused, address_allowed, attached  # noqa: E402
from tests import ENV  # noqa: E402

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

    def test_this_computers_own_network(self):
        """D-240: a public address is refused when a connection to it would pass no router."""
        CARD, TUNNEL = 2, 3

        def routes(family):
            net = ipaddress.ip_network
            if family == socket.AF_INET:
                return [(2, 2, net("93.184.216.34/32"), (CARD,)), (1, 2, net("93.184.216.0/26"), (CARD,)), (1, 16, net("0.0.0.0/0"), ()),
                        (1, 16, net("8.8.4.4/32"), ()),             # through a router
                        (1, 3, net("198.41.1.0/24"), (CARD,)),      # a second network, set up by hand
                        (1, 3, net("8.8.8.0/24"), (TUNNEL,)),       # what a VPN carries
                        (1, 2, net("9.9.9.0/24"), (TUNNEL,)),       # the VPN's own network
                        (1, 3, net("0.0.0.0/0"), (TUNNEL,))]        # everything through a VPN
            return [(2, 2, net("2606:4700:1:2::10/128"), (CARD,)), (1, 9, net("2606:4700:1:2::/64"), (CARD,)), (1, 9, net("::/0"), ())]
        r = fake_resolver({"own": ["93.184.216.34"], "near": ["93.184.216.35"], "own6": ["2606:4700:1:2::10"],
                           "near6": ["2606:4700:1:2::20"], "nat64": ["64:ff9b::5db8:d822"], "both": ["93.184.216.34", "1.1.1.1"],
                           "far": ["93.184.216.100"], "routed": ["8.8.4.4"], "vpn": ["8.8.8.8"], "far6": ["2606:4700:1:3::1"],
                           "second": ["198.41.1.7"], "vpn-own": ["9.9.9.9"]})
        with mock.patch.object(netguard, "_routes", routes), mock.patch.object(netguard, "_has_neighbours", lambda i: i == CARD):
            for h in ("own", "near", "own6", "near6", "nat64", "second", "vpn-own"):
                with self.subTest(host=h):
                    self.assertRaisesRegex(Refused, "own network", Policy().destination, h, 80, r)
            for h, ip in (("far", "93.184.216.100"), ("routed", "8.8.4.4"), ("vpn", "8.8.8.8"), ("far6", "2606:4700:1:3::1"),
                          ("both", "1.1.1.1")):
                with self.subTest(host=h):
                    self.assertEqual(Policy().destination(h, 80, r), (ip, 80))

    def test_reading_the_routes(self):
        """What the kernel's answer may look like (rtnetlink), from a socket that plays the kernel."""
        def attr(t, v):
            return struct.pack("=HH", 4 + len(v), t) + v + bytes(-len(v) % 4)

        def message(kind, body, flags=2):
            return struct.pack("=IHHII", 16 + len(body), kind, flags, 1, 0) + body + bytes(-len(body) % 4)

        def route(*attrs, bits=24):
            return message(24, struct.pack("=8BI", socket.AF_INET, bits, 0, 0, 254, 3, 0, 1, 0) + attr(1, bytes([198, 41, 1, 0])) + b"".join(attrs))

        def path(interface, *attrs):
            a = b"".join(attrs)
            return struct.pack("=HBBi", 8 + len(a), 0, 0, interface) + a
        done, card, gateway = message(3, bytes(4)), attr(4, struct.pack("=i", 2)), attr(5, bytes([10, 0, 0, 1]))

        def read(*packets):
            s = mock.MagicMock()
            s.__enter__.return_value = s
            s.recv.side_effect = packets
            with mock.patch.object(netguard.socket, "socket", lambda *a: s):
                return [r[3] for r in netguard._routes(socket.AF_INET)]
        self.assertEqual(read(route(card) + route(card, gateway), route(card), done), [(2,), (), (2,)])
        self.assertEqual(read(route(card, attr(30, bytes(4))) + done), [(2,)])                          # a nexthop object
        self.assertEqual(read(route(attr(9, path(2) + path(5, gateway))) + done), [(2,)])               # several paths
        self.assertEqual(read(route(attr(9, path(4, gateway) + path(5, gateway))) + done), [()])
        self.assertRaises(InterruptedError, read, route(card) + message(3, bytes(4), 0x12))
        for bad in (message(3, struct.pack("=i", -105)), message(2, bytes(20)), route(card)[:-4], route(struct.pack("=HH", 200, 4)),
                    route(struct.pack("=HH", 0, 4)), route(attr(9, struct.pack("=HBBi", 99, 0, 0, 2)))):
            with self.subTest(bad=bad):
                self.assertRaises(OSError, read, bad, done)

    def test_tunnels_have_no_neighbours(self):
        self.assertTrue(netguard._has_neighbours(0x7fffffff))       # unknown: judged like a network card
        for flags, there in ((0x1043, True), (0x10d1, False), (0x91, False), (0xc1, False)):      # up; tun, point to point, no ARP
            with mock.patch.object(netguard.socket, "if_indextoname", lambda i: "x0"), \
                    mock.patch.object(netguard.fcntl, "ioctl", lambda s, n, b: b[:16] + struct.pack("=H", flags) + b[18:]):
                self.assertIs(netguard._has_neighbours(2), there, hex(flags))

    def test_routes_that_cannot_be_read_refuse(self):
        r = fake_resolver({"pub": ["8.8.8.8"]})
        for e in (OSError("no netlink"), InterruptedError("changing")):
            with mock.patch.object(netguard, "_routes", side_effect=e):
                self.assertRaisesRegex(Refused, "cannot be told", Policy().destination, "pub", 80, r)
        with mock.patch.object(netguard, "_routes", side_effect=[InterruptedError(), []]):
            self.assertEqual(Policy().destination("pub", 80, r), ("8.8.8.8", 80))

    def test_the_kernels_routes(self):
        """The real table: loopback, and every address that this computer would use as its source."""
        own = {"127.0.0.1", "127.1.2.3"}
        for family, far in ((socket.AF_INET, "192.0.2.1"), (socket.AF_INET6, "2001:db8::1")):
            with socket.socket(family, socket.SOCK_DGRAM) as s:
                try:
                    s.connect((far, 9))         # chooses the source address; sends nothing
                    own.add(s.getsockname()[0])
                except OSError:
                    pass                        # no network of this family
        for ip in sorted(own):
            self.assertTrue(attached(ip), ip)
        self.assertFalse(attached("192.0.2.1"))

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
            if ENV.get("SW_VERBOSE"):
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
