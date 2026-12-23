"""Network guard of the browsing server (D-091, D-092): Chromium reaches the network only
through this filtering forward proxy, one per browser.

Every request Chromium makes (navigations, redirects, subresources, fetch, WebSocket,
service workers and the browser's own requests) goes to the proxy: Chromium is started
with --proxy-server pointing here and with --proxy-bypass-list=<-loopback>, which removes
Chromium's implicit bypass of loopback addresses. WebRTC is limited to proxied traffic.

For each request the proxy resolves the host name itself, once, keeps only addresses
that are globally routable (not loopback, private, link-local, shared, multicast,
reserved, unspecified or documentation ranges; IPv4-mapped IPv6 is checked as IPv4)
and that belong neither to this computer nor to a network it is attached to, whatever
their range (D-240), and connects to one of those addresses. Chromium never resolves names for proxied
requests, and the connection goes to the address that was checked, so a DNS answer that
changes between the check and the connection (rebinding) cannot reach a refused
address. HTTPS is tunnelled with CONNECT: TLS stays end to end between Chromium and the
site, with Chromium's normal certificate verification.

Exceptions for local test pages are exact (address, port) pairs given explicitly
(--allow-test-origin); normal operation has none.
"""
import fcntl
import ipaddress
import select
import socket
import socketserver
import struct
import sys
import threading
import time

HEAD_MAX = 65536
IDLE_SECONDS = 60
CONNECT_TIMEOUT = 15
NAT64 = ipaddress.ip_network("64:ff9b::/96")            # RFC 6052
GLOBAL6 = ipaddress.ip_network("2000::/3")              # all that is assigned as global unicast
# refused by name: what is_global says of these differs between Python versions
SPECIAL = [ipaddress.ip_network(n) for n in ("192.0.0.0/24", "2001::/32", "2002::/16", "3fff::/20")]


def reached(ip):
    """The address that a connection to ip arrives at: the IPv4 address inside a mapped or NAT64 one."""
    a = ipaddress.ip_address(ip)
    if a.version == 6 and (a.ipv4_mapped or a in NAT64):
        a = ipaddress.IPv4Address(int(a) & 0xFFFFFFFF)
    return a


def address_allowed(ip):
    """True if the address is globally routable unicast."""
    a = reached(ip)
    if a.version == 6 and a not in GLOBAL6 or any(a in n for n in SPECIAL if n.version == a.version):
        return False
    return a.is_global and not a.is_multicast


def _attributes(data, at, end):
    """{type: value} of the netlink attributes in data[at:end]."""
    out = {}
    while at + 4 <= end:
        n, t = struct.unpack_from("=HH", data, at)
        if n < 4 or at + n > end:
            raise OSError("the routes cannot be read")
        out[t & 0x3FFF] = data[at + 4:at + n]
        at += (n + 3) & ~3
    return out


def _direct(attrs):
    """The interfaces over which a route reaches its network without a router."""
    GATEWAY, VIA = 5, 18                    # RTA_GATEWAY, RTA_VIA
    paths = attrs.get(9)                    # RTA_MULTIPATH: a list of struct rtnexthop
    if paths is None:
        return () if GATEWAY in attrs or VIA in attrs else (int.from_bytes(attrs.get(4, b""), sys.byteorder),)     # RTA_OIF
    out, at = [], 0
    while at + 8 <= len(paths):
        n, _, _, interface = struct.unpack_from("=HBBi", paths, at)
        if n < 8 or at + n > len(paths):
            raise OSError("the routes cannot be read")
        path = _attributes(paths, at + 8, at + n)
        if GATEWAY not in path and VIA not in path:
            out.append(interface)
        at += (n + 3) & ~3
    return tuple(out)


def _routes(family):
    """The kernel's routes, all tables: (type, protocol, network, interfaces that reach it without a router)."""
    NLMSG_ERROR, NLMSG_DONE, RTM_GETROUTE, REQUEST_DUMP, NLM_F_DUMP_INTR = 2, 3, 26, 0x301, 0x10
    out = []
    with socket.socket(socket.AF_NETLINK, socket.SOCK_RAW, socket.NETLINK_ROUTE) as s:
        s.settimeout(5)
        s.bind((0, 0))
        s.sendto(struct.pack("=IHHIIB11x", 28, RTM_GETROUTE, REQUEST_DUMP, 1, 0, family), (0, 0))
        while True:
            data = s.recv(1 << 18)
            at = 0
            while at + 16 <= len(data):
                size, kind, flags = struct.unpack_from("=IHH", data, at)
                if size < 16 or at + size > len(data):
                    raise OSError("the routes cannot be read")
                if flags & NLM_F_DUMP_INTR:         # may come with the last message only
                    raise InterruptedError("the routes keep changing")
                if kind == NLMSG_DONE and not any(data[at + 16:at + 20]):       # an error code may follow
                    return out
                if kind in (NLMSG_DONE, NLMSG_ERROR) or size < 28:
                    raise OSError("the routes cannot be read")
                fam, bits, _, _, _, proto, _, rtype = struct.unpack_from("=8B", data, at + 16)
                attrs = _attributes(data, at + 28, at + size)
                if fam == family:
                    dst = attrs.get(1, bytes(4 if fam == socket.AF_INET else 16))       # RTA_DST
                    out.append((rtype, proto, ipaddress.ip_network((dst, bits)), _direct(attrs)))
                at += (size + 3) & ~3


def _has_neighbours(interface):
    """True if other devices are found on the interface by ARP or neighbour discovery: Ethernet, Wi-Fi, bridges. Not a VPN's
    tunnel or a line to one other end. True if it cannot be told."""
    IFF_POINTOPOINT, IFF_NOARP = 0x10, 0x80
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            r = fcntl.ioctl(s, 0x8913, struct.pack("=16s24x", socket.if_indextoname(interface).encode()))      # SIOCGIFFLAGS
        return not struct.unpack_from("=H", r, 16)[0] & (IFF_POINTOPOINT | IFF_NOARP)
    except (OSError, OverflowError):
        return True


def attached(ip):
    """True if the address is this computer's own or in a network that it is attached to: a connection to it
    passes no router, and no firewall outside. Raises OSError if that cannot be found out."""
    a = reached(ip)
    for tries in range(3):
        try:
            routes = _routes(socket.AF_INET if a.version == 4 else socket.AF_INET6)
            break
        except InterruptedError:
            if tries == 2:
                raise
    LOCAL, UNICAST = (2, 3, 4), 1               # RTN_LOCAL, RTN_BROADCAST, RTN_ANYCAST; RTN_UNICAST
    FOR_AN_ADDRESS = (2, 9, 16)                 # RTPROT_KERNEL, RTPROT_RA, RTPROT_DHCP
    for kind, proto, net, direct in routes:
        if a in net and (kind in LOCAL or kind == UNICAST and net.prefixlen and direct
                         # through a tunnel only the networks of its own address: a VPN may carry all other traffic
                         and (proto in FOR_AN_ADDRESS or any(map(_has_neighbours, direct)))):
            return True
    return False


class Refused(Exception):
    pass


class Policy:
    def __init__(self, test_origins=(), test_only=False):
        # exact (address, port) pairs allowed although not global: local test pages only
        self.test_origins = {(str(ipaddress.ip_address(h)), int(p)) for h, p in test_origins}
        self.test_only = test_only

    def for_tests(self):
        """This policy for the pinned test browsers (D-235): the loopback test origins, nothing else.
        There is no setting that lifts it."""
        return Policy([o for o in self.test_origins if ipaddress.ip_address(o[0]).is_loopback], test_only=True)

    @staticmethod
    def attached(ip):
        try:
            return attached(ip)
        except (OSError, ValueError) as e:
            raise Refused(f"{ip}: it cannot be told whether it belongs to this computer's own network: {e}") from e

    def destination(self, host, port, resolver=socket.getaddrinfo):
        """The (address, port) to connect to for host:port, or Refused."""
        host = host.strip("[]")
        if not host or not 0 < port < 65536:
            raise Refused("invalid destination")
        if self.test_only:
            try:
                local = ipaddress.ip_address(host).is_loopback
            except ValueError:
                local = host.lower() == "localhost" or host.lower().endswith(".localhost")
            if not local:               # refused before the name is resolved
                raise Refused(f"{host}: the pinned test browser opens local test pages only; browsing needs "
                              f"the system browser")
        try:
            infos = resolver(host, port, type=socket.SOCK_STREAM)
        except (socket.gaierror, UnicodeError) as e:
            raise Refused(f"cannot resolve {host}: {e}")
        addrs = []
        for info in infos:
            ip = info[4][0].split("%")[0]
            if ip not in addrs:
                addrs.append(ip)
        for ip in addrs:
            if (str(ipaddress.ip_address(ip)), port) in self.test_origins:
                return ip, port
        for ip in addrs:
            if not self.test_only and address_allowed(ip) and not self.attached(ip):
                return ip, port
        raise Refused(f"{host} resolves only to non-public addresses or to this computer's own network "
                      f"({', '.join(addrs[:4])})")


# Said of a destination that the normal rules admit. For a private address it means that those rules
# are broken: the qualification looks for it.
ONLY_LOCAL = "only local pages are opened here"


class LocalPolicy(Policy):
    """The system browser's qualification and tests: the normal rules, and then no public destination
    either. An unproven browser, and what a full browser asks for on its own, stay on this computer."""

    def __init__(self, test_origins=()):
        super().__init__([o for o in test_origins if ipaddress.ip_address(o[0]).is_loopback])

    def destination(self, host, port, resolver=socket.getaddrinfo):
        name = host.strip("[]").lower()
        try:
            ipaddress.ip_address(name)
        except ValueError:
            if name != "localhost":
                raise Refused(f"{host}: {ONLY_LOCAL}") from None
        dest = super().destination(host, port, resolver)
        if (str(ipaddress.ip_address(dest[0])), port) not in self.test_origins:
            raise Refused(f"{host}: {ONLY_LOCAL}")
        return dest


def _relay(a, b):
    socks = [a, b]
    last = time.monotonic()
    while True:
        r, _, _ = select.select(socks, [], [], 5)
        if not r:
            if time.monotonic() - last > IDLE_SECONDS:
                return
            continue
        last = time.monotonic()
        for s in r:
            try:
                data = s.recv(65536)
            except OSError:
                return
            if not data:
                return
            try:
                (b if s is a else a).sendall(data)
            except OSError:
                return


class _Handler(socketserver.BaseRequestHandler):
    def handle(self):
        g = self.server.guard
        c = self.request
        c.settimeout(30)
        head = b""
        try:
            while b"\r\n\r\n" not in head:
                part = c.recv(8192)
                if not part:
                    return
                head += part
                if len(head) > HEAD_MAX:
                    return self.reply(400, "request head too long")
        except OSError:
            return
        head, _, rest = head.partition(b"\r\n\r\n")
        lines = head.split(b"\r\n")
        try:
            method, target, version = lines[0].decode("latin-1").split(" ")
        except ValueError:
            return self.reply(400, "malformed request line")
        if g.blocked:
            g.note("stopped", f"{method} {target[:120]}")
            return self.reply(403, "the load was stopped")
        try:
            if method == "CONNECT":
                host, _, port = target.rpartition(":")
                dest = g.policy.destination(host, int(port))
                try:
                    up = socket.create_connection(dest, timeout=CONNECT_TIMEOUT)
                except ConnectionRefusedError:
                    # Positive evidence of a refusal before a tunnel existed (D-217).
                    # A generic 502 or Chromium tunnel error is insufficient.
                    g.note("connect_refused", target)
                    return self.reply(502, "connection refused")
                g.note("allowed", f"CONNECT {target} -> {dest[0]}")
                c.sendall(b"HTTP/1.1 200 Connection Established\r\n\r\n")
                if rest:
                    up.sendall(rest)
            else:
                if not target.startswith("http://"):
                    return self.reply(400, "only absolute http:// requests and CONNECT")
                hostport, slash, path = target[7:].partition("/")
                host, port = (hostport.rsplit(":", 1) + ["80"])[:2] if not hostport.startswith("[") \
                    else (hostport.split("]")[0] + "]", (hostport.split("]:") + ["80"])[1])
                dest = g.policy.destination(host, int(port))
                up = socket.create_connection(dest, timeout=CONNECT_TIMEOUT)
                g.note("allowed", f"{method} {target[:120]} -> {dest[0]}")
                out = [f"{method} /{path} {version}".encode("latin-1")]
                for h in lines[1:]:
                    name = h.split(b":", 1)[0].strip().lower()
                    if name not in (b"proxy-connection", b"connection", b"keep-alive", b"proxy-authorization"):
                        out.append(h)
                out.append(b"Connection: close")
                up.sendall(b"\r\n".join(out) + b"\r\n\r\n" + rest)
        except Refused as e:
            g.note("refused", f"{method} {target[:120]}: {e}")
            return self.reply(403, f"refused by the Splitweb server: {e}")
        except (OSError, ValueError) as e:
            g.note("failed", f"{method} {target[:120]}: {e}")
            return self.reply(502, f"cannot connect: {e}")
        pair = (c, up)
        with g.lock:
            g.active.add(pair)
        try:
            if g.blocked:       # stopped while this connection was being made
                return
            up.settimeout(None)
            c.settimeout(None)
            _relay(c, up)
        finally:
            with g.lock:
                g.active.discard(pair)
            up.close()

    def reply(self, code, text):
        body = text.encode("ascii", "replace")
        reason = {400: "Bad Request", 403: "Forbidden", 502: "Bad Gateway"}[code]
        try:
            self.request.sendall(f"HTTP/1.1 {code} {reason}\r\nContent-Type: text/plain\r\n"
                                 f"X-Splitweb-Refused: {code == 403 and 1 or 0}\r\n"
                                 f"Content-Length: {len(body)}\r\nConnection: close\r\n\r\n".encode() + body)
        except OSError:
            pass


class _Server(socketserver.ThreadingTCPServer):
    daemon_threads = True
    allow_reuse_address = True


class Guard:
    """The proxy of one browser: start(), port, chromium_args(), events, stop()."""

    def __init__(self, policy, log=None):
        self.policy, self.log = policy, log
        self.lock = threading.Lock()
        self.events = []        # (kind, text): allowed, refused, connect_refused, failed, stopped
        self.active = set()     # (client, upstream) sockets being relayed
        self.blocked = False
        self.srv = _Server(("127.0.0.1", 0), _Handler)
        self.srv.guard = self
        self.port = self.srv.server_address[1]
        self.thread = threading.Thread(target=self.srv.serve_forever, daemon=True)

    def start(self):
        self.thread.start()
        return self

    def note(self, kind, text):
        with self.lock:
            self.events.append((kind, text))
        if self.log and kind not in ("allowed", "stopped"):
            self.log(f"network guard: {kind} {text}")

    def take(self):
        with self.lock:
            ev, self.events = self.events, []
        return ev

    def abort(self):
        """Stops everything the browser is loading: closes the connections being relayed
        and refuses new requests until resume(). Callable from any thread."""
        with self.lock:
            self.blocked = True
            pairs = list(self.active)
        for pair in pairs:
            for sock in pair:
                try:
                    sock.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass

    def resume(self):
        self.blocked = False

    def chromium_args(self):
        return [f"--proxy-server=http://127.0.0.1:{self.port}",
                "--proxy-bypass-list=<-loopback>",
                # the same policy under both its names: the headless shell reads the first only, the
                # full browser the second only, and each ignores the other (D-236)
                "--force-webrtc-ip-handling-policy=disable_non_proxied_udp",
                "--webrtc-ip-handling-policy=disable_non_proxied_udp"]

    def stop(self):
        self.srv.shutdown()
        self.srv.server_close()
