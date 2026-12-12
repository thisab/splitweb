"""Splitweb server core: the protocol, sessions, capability adaptation and flow control
shared by the synthetic test server (tools/synthetic/server.py) and the browsing server
(server/browse.py) (D-091).

A server subclasses Session and provides pages: resolve() maps an address the client
typed to a history entry, page() builds the Page of an entry, and the download hooks
provide files. Everything on the wire (handshake, keepalive, history, BACK, FORWARD,
RELOAD, STOP, CLICK hit-testing, downloads with credit, and the adaptation of a Page to
the client's faces, pixel format, palette, image limits, max_message and
document_budget) is here, once. No Chromium import: the synthetic server runs without it.

Protocol 0.4 (C2g g3). Images: a Page carries its images as `imgplan.ImageIn` (content key,
candidate forms from `imgenc`, glyph flag, or the placeholder reason of an image that was not
captured); build() hands them to the session's `imgplan.Planner` in planner order and emits its
decisions in the order of docs/c2/C2G-SERVER-MIGRATION.md §3.3: frees allowed before the
document, BEGIN_DOCUMENT, frees and registrations, fonts, records (IMAGE_PLACEHOLDER in place of
each pixel image not sent), SCROLL_TO, END_DOCUMENT, then the frees its end allows.
"""
import select
import socket
import socketserver
import struct
import sys
import threading
import time
import traceback
import zlib
from pathlib import Path
from urllib.parse import unquote, urldefrag, urljoin, urlsplit, urlunsplit

from . import imgenc as E
from . import imgplan as G
from . import imgresize as R
from .ref04 import P

ROOT = Path(__file__).resolve().parents[2]

SERVER_MAX_MESSAGE = 65536
CHARSET = 1                                  # windows-1252
FORMATS = {P.PAL8: "pal8", P.RGB555: "rgb555", P.RGB565: "rgb565", P.RGB888: "rgb888"}
# The features a server implements and enables when offered (5.9, 5.10): the navigation
# controls need no feature; the image codecs (11, 12) are always implemented (JPEG can be
# disabled with --no-jpeg, D-137 U9); masks (9, 10) only where a server makes them (the
# synthetic server; Session.FEATURES).
FEATURES = {P.F_STICKY, P.F_STRETCH, P.F_DOWNLOADS, P.F_SCROLL, P.F_DEFLATE, P.F_JPEG}
DL_CHUNK = 8192
U32_MAX = 0xFFFFFFFF
DOC_OPS = {P.RECT, P.TEXT, P.DRAW_IMAGE, P.INTERACTIVE_REGION, P.LAYER, P.DRAW_MASK,
           P.IMAGE_PLACEHOLDER}
REPORT_LOG_MAX = 256        # distinct (code, subject) CLIENT_ERRORs logged per session
log_lock = threading.Lock()


def log(sid, text):
    with log_lock:
        print(f"{time.strftime('%H:%M:%S')} [{sid}] {text}", flush=True)


# ------------------------------------------------------------------- pages

class Page:
    """One document, independent of any session: page-local font and image ids."""

    def __init__(self, url, title, w, h, bg, fonts, images, objects, anchors=None):
        self.url, self.title, self.w, self.h, self.bg = url, title, w, h, bg
        self.fonts = fonts      # local id -> (face, size fx, strike, decoration)
        self.images = images    # image key (DRAW_IMAGE/DRAW_MASK image_id) -> imgplan.ImageIn
        self.objects = objects  # object dicts in paint order, local ids
        self.anchors = anchors or {}    # fragment name -> (x, y) fx of its target (D-115)


def same_document(a, b):
    """Two URLs that differ at most in their fragment."""
    return bool(a and b) and urldefrag(a)[0] == urldefrag(b)[0]


def norm(url):
    """A URL for comparison: lower-case scheme and host, "/" for an empty path."""
    p = urlsplit(url)
    return urlunsplit((p.scheme.lower(), p.netloc.lower(), p.path or "/", p.query, p.fragment))


def fragment_target(page, url):
    """The (x, y) fx a URL's fragment scrolls to in page (D-115): the element with that id
    (as written, then percent-decoded), "top" or an empty fragment for the top; None
    when the URL has no fragment or the fragment names nothing."""
    if "#" not in url:
        return None
    frag = url.split("#", 1)[1]
    for name in (frag, unquote(frag)):
        if name in page.anchors:
            return page.anchors[name]
    if frag == "" or unquote(frag).lower() == "top":
        return (0, 0)
    return None


def encode_pixels(w, h, pixel, fmt, palette):
    """Image data in a pixel format; PAL8 maps each color to the nearest palette entry."""
    bpp = {1: 8, 2: 16, 3: 16, 4: 24}[fmt]
    stride = (w * bpp + 31) // 32 * 4
    near = {}
    rows = []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            r, g, b = pixel(x, y)
            if fmt == 1:
                if (r, g, b) not in near:
                    near[(r, g, b)] = min(range(len(palette)), key=lambda i: (palette[i][0] - r) ** 2
                                          + (palette[i][1] - g) ** 2 + (palette[i][2] - b) ** 2)
                row.append(near[(r, g, b)])
            elif fmt == 2:
                row += struct.pack("<H", (r >> 3) << 10 | (g >> 3) << 5 | (b >> 3))
            elif fmt == 3:
                row += struct.pack("<H", (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3))
            else:
                row += bytes((b, g, r))
        row += bytes(stride - len(row))
        rows.append(bytes(row))
    return b"".join(rows)


class Download:
    def __init__(self, i, url, spec, timeout):
        self.id, self.url = i, url
        self.name, self.size, self.known, self.fail_at, expiry = spec
        self.state = "offered"
        self.expires = time.monotonic() + (expiry or timeout)
        self.granted = self.sent = 0
        self.max_size = P.U64_MAX
        self.crc = 0
        self.t0 = None


# ----------------------------------------------------------------- session

class Closed(Exception):
    pass
class Session:
    """One client connection. Subclasses provide the pages (the hooks below)."""

    PEER_NAME = b"splitweb-server"
    FEATURES = FEATURES

    # ----------------------------------------------------------- hooks
    def resolve(self, typed):
        """(entry key, announced URL) for an address as the client sent it, or None."""
        return None

    def no_page(self, typed):
        return f"no page for {typed}"

    def page(self, key):
        """The Page of a history entry (for this session's format, palette, viewport)."""
        raise NotImplementedError

    def is_download(self, key):
        return False

    def download_spec(self, url):
        """(file name, size, size announced, fail after, offer expiry) or None."""
        return None

    def download_data(self, d, offset, n):
        raise NotImplementedError

    def open_entry(self, r):
        """A new history entry the client navigated to: shown at once by default."""
        self.show()

    def deliver(self, key, data):
        """Sends a built document."""
        self.send(data)

    def link_target(self, region):
        """The URL a click on a LINK region of the shown document goes to."""
        return urljoin(self.history[self.shown][1], region["href"].decode("ascii", "replace"))

    def after_hello(self):
        """Called once HELLO_ACK is sent (sessions start their resources here)."""

    def close(self):
        """Releases the session's resources; called once, however the session ends."""

    # ----------------------------------------------------------- state
    def __init__(self, sock, sid, args):
        self.sock, self.sid, self.a = sock, sid, args
        self.inbuf = bytearray()
        self.last_recv = self.last_send = time.monotonic()
        self.revision = 0
        self.fonts = {}                 # (face, size, strike, decoration) -> session font id
        self.planner = None             # imgplan.Planner, from HELLO
        self.reported = set()           # (code, subject) of the CLIENT_ERRORs logged
        self.reports_quiet = 0
        self.history, self.at = [], -1
        self.sent = None                # (revision, objects sent) of the last document
        self.shown = -1                 # history entry of the last document sent
        self.last_page = None           # the Page of the last document sent, for fragments
        self.pending = None             # (deadline, entry) of a page still loading
        self.dl = None                  # the open download
        self.dl_last = 0
        self.ping_token = 0
        self.features = []

    # transport
    def send(self, data):
        n = self.a.write_chunk or len(data)
        for i in range(0, len(data), n):
            self.sock.sendall(data[i:i + n])
            if self.a.write_delay:
                time.sleep(self.a.write_delay / 1000)
        self.last_send = time.monotonic()

    def frame(self, msg):
        b = P.encode_frame(msg)
        if hasattr(self, "cmax") and len(b) > self.cmax:
            raise AssertionError(f"frame of {len(b)} bytes over the client's max_message")
        return b

    def poll(self, timeout):
        """Reads what has arrived, waiting at most timeout seconds."""
        r, _, _ = select.select([self.sock], [], [], timeout)
        if r:
            got = self.sock.recv(65536)
            if not got:
                raise Closed("connection closed by the client")
            self.inbuf += got
            self.last_recv = time.monotonic()
        self.idle()

    def read(self, n, deadline=None):
        while len(self.inbuf) < n:
            if deadline and time.monotonic() > deadline:
                raise Closed("preamble timeout")
            self.poll(1.0)
        out = bytes(self.inbuf[:n])
        del self.inbuf[:n]
        return out

    def next_frame(self):
        """A complete frame from the input, or None."""
        if len(self.inbuf) < 6:
            return None
        n, op = struct.unpack_from("<IH", self.inbuf)
        if n + 6 > SERVER_MAX_MESSAGE:
            self.error(2, 1, op, f"frame of {n + 6} bytes")
        if len(self.inbuf) < 6 + n:
            return None
        payload = bytes(self.inbuf[6:6 + n])
        del self.inbuf[:6 + n]
        return op, payload

    def idle(self):
        if not hasattr(self, "ping"):
            return
        now = time.monotonic()
        if now - self.last_recv > 3 * self.ping:
            raise Closed(f"nothing received for {3 * self.ping} s")
        if now - self.last_send >= self.ping:
            self.ping_token += 1
            self.send(self.frame({"op": P.PING, "token": self.ping_token}))

    def error(self, code, fatal, subject, text):
        log(self.sid, f"ERROR {code} {'fatal' if fatal else 'non-fatal'}: {text}")
        self.send(P.encode_frame({"op": P.ERROR, "code": code, "fatal": fatal, "subject": subject,
                                  "message": text.encode("ascii", "replace")[:500]}))
        if fatal:
            raise Closed("fatal error sent")

    # protocol
    def run(self):
        pre = self.read(8, deadline=time.monotonic() + 10)
        if pre[:4] != P.MAGIC:
            raise Closed("not a Splitweb client (magic)")
        major, minor = pre[4], pre[5]
        if (major, minor) != P.VERSION:
            # 6.2, 6.3: exact match only; the reason names both versions
            reason = f"client {major}.{minor} not supported; server speaks {P.VERSION[0]}.{P.VERSION[1]}"
            self.send(P.server_preamble(1, P.VERSION[0], P.VERSION[1], reason.encode("ascii")))
            refuse_close(self.sock)
            raise Closed(f"client version {major}.{minor} refused")
        self.send(P.server_preamble(0, P.VERSION[0], P.VERSION[1]))
        first = True
        while True:
            f = self.next_frame()
            if f is None:
                self.tick()
                if self.dl_ready():
                    self.dl_send()
                    self.poll(0)
                else:
                    self.poll(0.2)
                continue
            op, payload = f
            if op not in P.SCHEMAS or op & 0xFF00 not in (0x0000, 0x0100):
                if op >= P.PLATFORM_OPS:      # 7.1: platform-specific and experimental
                    continue
                if op in P.UNIMPLEMENTED_OPS or op in P.SCHEMAS:
                    self.error(1, 1, op, f"{P.NAMES[op]} is not a client message")
                self.error(9, 1, op, f"unsupported message 0x{op:04x}")
            try:
                msg, problems = P.decode_payload(op, payload)
            except P.ProtocolError as e:
                self.error(1, 1, op, str(e))
            if problems:
                self.error(1, 1, op, "; ".join(problems))
            if first != (op == P.HELLO):
                self.error(1, 1, op, "HELLO must be the first frame, and only the first")
            first = False
            if op in P.FEATURE_OF and P.FEATURE_OF[op] not in self.features:
                self.error(1, 1, op, f"{P.NAMES[op]} without the {P.FEATURES[P.FEATURE_OF[op]]} feature")
            getattr(self, "on_" + P.NAMES[op].lower(), self.unexpected)(msg)

    def unexpected(self, msg):
        self.error(1, 1, msg["op"], f"{P.NAMES[msg['op']]} is not a client message")

    def on_hello(self, msg):
        # TLV, capability-value and feature rules (5.1, 5.9, 5.10), as the reference checks them
        problems = []
        P.StreamChecker(P.Session("c2s")).on_hello(None, msg, problems)
        # a missing capability, and LIMITS values that break the relations of 5.6, are
        # UNSUPPORTED_CAPABILITY (6.4), reported below
        unsupported = [x for x in problems if x.endswith("the server answers UNSUPPORTED_CAPABILITY")]
        problems = [x for x in problems if not x.startswith("required TLV") and x not in unsupported
                    and x != "PIXEL_FORMATS lists PAL8 but PALETTE is missing"]
        if problems:
            self.error(1, 1, P.HELLO, "; ".join(problems))
        caps = {}
        for e in msg["tlvs"]:
            if e["type"] in P.TLV_NAMES:
                v, _ = P.parse_tlv(e["type"], e["raw"])
                caps.setdefault(e["type"], []).append(v)
        for t in (P.T_VIEWPORT, P.T_PIXEL_FORMATS, P.T_CHARSETS, P.T_LIMITS):
            if t not in caps:
                self.error(3, 1, 0, f"HELLO without {P.TLV_NAMES[t]}")
        if CHARSET not in caps[P.T_CHARSETS][0]["charsets"]:
            self.error(3, 1, 0, "no charset in common (this server sends windows-1252)")
        fmts = [f for f in caps[P.T_PIXEL_FORMATS][0]["formats"] if f in FORMATS]
        if not fmts:
            self.error(3, 1, 0, "no pixel format in common")
        self.fmt = fmts[0]
        self.palette = [tuple(c) for c in caps[P.T_PALETTE][0]["colors"]] if P.T_PALETTE in caps else []
        if self.fmt == P.PAL8 and not self.palette:
            self.error(3, 1, 0, "PAL8 without PALETTE")
        lim = caps[P.T_LIMITS][0]
        if unsupported:
            self.error(3, 1, 0, "; ".join(unsupported))
        try:
            self.limits = G.Limits(lim["max_images"], lim["image_budget"], lim["decode_reserve"],
                                   lim["max_encoded"], lim["max_decoded"])
        except G.InvalidLimits as e:
            self.error(3, 1, 0, f"LIMITS: {e}")
        self.cmax, self.budget = lim["max_message"], lim["document_budget"]
        vp = caps[P.T_VIEWPORT][0]
        self.vw, self.vh = vp["width"], vp["height"]
        self.faces = {f["face_id"] for f in caps.get(P.T_FONT, []) if f["charset"] == CHARSET}
        self.face_info = {f["face_id"]: (f["family"].decode("ascii", "replace"), f["style"])
                          for f in caps.get(P.T_FONT, []) if f["charset"] == CHARSET}
        offered = set(caps[P.T_FEATURES][0]["features"]) if P.T_FEATURES in caps else set()
        implemented = set(self.FEATURES) - ({P.F_JPEG} if getattr(self.a, "no_jpeg", False) else set())
        self.features = sorted(offered & implemented)    # 5.10: only implemented features
        # the encoding policy (IMAGES.md §11) and the image table (§10.5) of the session
        self.policy = E.Policy(self.fmt, tuple(self.palette) if self.fmt == P.PAL8 else (),
                               deflate=P.F_DEFLATE in self.features, jpeg=P.F_JPEG in self.features)
        self.planner = G.Planner(self.limits, start_id=getattr(self.a, "first_image_id", 1))
        # adaptive image resolution (D6.2): needs IMAGE_STRETCH, since a reduced crop is drawn
        # into the box it was cut from
        mode = R.resolve_mode(getattr(self.a, "image_resize", "auto"), self.fmt)
        self.strategy = R.Strategy(R.Config(mode), self.fmt, P.F_STRETCH in self.features)
        self.ping = self.a.ping_interval
        peer = caps.get(P.T_PEER_INFO, [{"name": b"?", "platform": b"?"}])[0]
        log(self.sid, f"protocol {P.VERSION[0]}.{P.VERSION[1]}; HELLO from {peer['name'].decode('ascii', 'replace')} "
                      f"({peer['platform'].decode('ascii', 'replace')}): viewport {self.vw}x{self.vh}, "
                      f"format {FORMATS[self.fmt]}, max_message {self.cmax}, image_budget "
                      f"{self.limits.image_budget}, decode_reserve {self.limits.decode_reserve}, max_encoded "
                      f"{self.limits.max_encoded}, max_decoded {self.limits.max_decoded}, max_images "
                      f"{self.limits.max_images}, document_budget {self.budget}, faces {sorted(self.faces)}, "
                      f"features {self.features}"
                      + (" (JPEG provisional, D-137 U9)" if P.F_JPEG in self.features else ""))
        tl = [P.encode_tlv(P.T_FEATURES, {"features": self.features}),
              P.encode_tlv(P.T_PEER_INFO, {"name": self.PEER_NAME, "platform": b"python"})]
        self.send(self.frame({"op": P.HELLO_ACK, "session_id": self.sid, "max_message": SERVER_MAX_MESSAGE,
                              "ping_interval": self.ping, "charset": CHARSET, "pixel_format": self.fmt,
                              "tlvs": tl}))
        self.after_hello()

    def on_ping(self, msg):
        self.send(self.frame({"op": P.PONG, "token": msg["token"]}))

    def on_pong(self, msg):
        pass

    def on_client_error(self, msg):
        """Client reports (C2g plan §3.4; D-137 U3, U15). Each (code, subject) is logged once,
        at most REPORT_LOG_MAX of them per session."""
        code, subj = msg["code"], msg["subject"]
        if (code, subj) not in self.reported and len(self.reported) < REPORT_LOG_MAX:
            self.reported.add((code, subj))
            log(self.sid, f"CLIENT_ERROR {code} {P.ERROR_CODES.get(code, ('?',))[0]} subject {subj}: "
                          f"{msg['message'].decode('ascii', 'replace')[:200]}")
        else:
            self.reports_quiet += 1
        pl = self.planner
        frees = []
        if code == 8:               # CACHE_OVERFLOW: the registration was refused
            if pl.cache_overflow(subj):
                log(self.sid, f"warning: image {subj} refused by the client (CACHE_OVERFLOW); "
                              f"U is now {pl.used()}")
        elif code == 11:            # OUT_OF_MEMORY: an image id or a revision (U3)
            image, revision, frees = pl.out_of_memory(subj)
            if revision and self.budget:
                self.budget = max(1, self.budget // 2)  # 9.8: half the budget from now on
                log(self.sid, f"document_budget halved to {self.budget}")
        elif code == 12:            # DECODE_FAILED (9.4.3, U15)
            frees = pl.decode_failed(subj)
        elif code == 13:            # DECODE_NO_MEMORY: counted only
            pl.decode_no_memory(subj)
        for a in frees:
            self.send(self.frame({"op": P.FREE_IMAGE, "image_id": a[1]}))
        if P.ERROR_CODES.get(code, ("", "", False))[2]:
            raise Closed("fatal CLIENT_ERROR")

    def on_navigate(self, msg):
        self.go(msg["url"].decode("cp1252", "replace"))

    def go(self, typed):
        """A navigation to an address (typed, or the destination of a link)."""
        r = self.resolve(typed)
        if not r:
            self.error(4, 0, 0, self.no_page(typed))
            return
        if self.is_download(r[0]):
            self.offer(r[1])
            return
        if self.fragment_of_shown(r):
            return
        self.abandon()
        del self.history[self.at + 1:]
        self.history.append(r)
        self.at = len(self.history) - 1
        self.open_entry(r)

    # fragments of the document shown (D-094, D-115)
    def fragment_of_shown(self, r):
        """A link or address to a fragment of the document shown: a new history entry
        without a new load. Returns False when r is another document."""
        if self.shown < 0 or self.last_page is None or "#" not in r[1]:
            return False
        current = self.history[self.shown][1]
        if not same_document(norm(r[1]), norm(current)):
            return False
        self.abandon()
        if norm(r[1]) == norm(current):
            log(self.sid, f"{r[1]}: the fragment shown, scrolled to again")
            if P.F_SCROLL in self.features:
                self.scroll_to_fragment()
            return True
        del self.history[self.shown + 1:]
        self.history.append(r)
        self.at = self.shown = len(self.history) - 1
        self.show_fragment()
        return True

    def show_fragment(self):
        """The entry self.shown is another fragment of the document shown: with
        SCROLL_POSITION a FRAGMENT, else the same page again as a new document."""
        if P.F_SCROLL in self.features:
            self.scroll_to_fragment()
        else:
            log(self.sid, f"{self.history[self.shown][1]}: fragment of the document shown, sent again "
                          f"(the client did not enable SCROLL_POSITION)")
            self.present(self.last_page, time.monotonic())

    def scroll_to_fragment(self):
        url = self.history[self.shown][1]
        t = fragment_target(self.last_page, url)
        x, y = t if t else (0, 0)
        self.send(self.frame({"op": P.SCROLL_TO, "revision": self.sent[0], "x": x, "y": y,
                              "reason": 1, "flags": 0 if t else P.SCROLL_URL_ONLY,
                              "url": url.encode("ascii", "replace")[:P.SCROLL_URL_MAX]}))
        log(self.sid, f"SCROLL_TO FRAGMENT {url}: " + (f"{x / 64:.0f},{y / 64:.0f}" if t else
                                                        "no target, address only"))

    def abandon(self):
        """Abandons a page still loading: it never became the current entry."""
        if self.pending:
            log(self.sid, f"abandoned loading {self.history[self.pending[1]][1]}")
            del self.history[self.pending[1]:]
            self.at = self.shown if self.shown < len(self.history) else len(self.history) - 1
            self.pending = None

    def tick(self):
        if self.pending and time.monotonic() >= self.pending[0]:
            self.pending = None
            self.show()
        if self.dl and self.dl.state == "offered" and time.monotonic() >= self.dl.expires:
            self.dl_end(2, "the offer expired")

    def on_back(self, msg):
        self.abandon()
        if self.at > 0:
            self.at -= 1
            self.show()

    def on_forward(self, msg):
        self.abandon()
        if self.at < len(self.history) - 1:
            self.at += 1
            self.show()

    def on_reload(self, msg):
        self.abandon()
        if self.shown >= 0:
            self.at = self.shown
            log(self.sid, "RELOAD")
            self.show()

    def on_stop(self, msg):
        log(self.sid, "STOP" + (" (a page was loading)" if self.pending else ": nothing in progress"))
        self.abandon()     # nothing was committed, so no document follows

    # downloads (10.8)
    def offer(self, url):
        spec = self.download_spec(url)
        if spec is None:
            self.error(4, 0, 0, f"no file at {url}")
            return
        if P.F_DOWNLOADS not in self.features:
            self.error(4, 0, 0, "the client did not enable DOWNLOADS: the file cannot be sent")
            return
        if self.dl:
            self.error(4, 0, 0, "a download is already in progress")
            return
        self.dl_last += 1
        d = self.dl = Download(self.dl_last, url, spec, self.a.offer_timeout)
        name = d.name.encode("cp1252", "replace")[:P.DL_FILENAME_MAX]
        name = bytes(b if b >= 0x20 and not 0x7F <= b <= 0x9F else 0x3F for b in name)
        log(self.sid, f"DOWNLOAD_OFFER {d.id} {url}: {d.name!r}, {d.size} bytes"
                      f"{'' if d.known else ' (size not announced)'}")
        self.send(self.frame({"op": P.DOWNLOAD_OFFER, "download_id": d.id,
                              "flags": P.DL_SIZE_KNOWN if d.known else 0,
                              "size": d.size if d.known else 0, "filename": name,
                              "url": url.encode("ascii", "replace")[:P.DL_URL_MAX]}))

    def dl_get(self, msg):
        """The open download a client message names, or None when it is closed (ignored)."""
        i = msg["download_id"]
        if i == 0 or i > self.dl_last:
            self.error(1, 1, msg["op"], f"download_id {i} was never offered")
        if self.dl is None or self.dl.id != i:
            log(self.sid, f"{P.NAMES[msg['op']]} for closed download {i}: ignored")
            return None
        return self.dl

    def on_download_accept(self, msg):
        d = self.dl_get(msg)
        if d is None:
            return
        if d.state != "offered":
            self.error(1, 1, msg["op"], "DOWNLOAD_ACCEPT twice")
        if msg["credit"] == 0:
            self.error(1, 1, msg["op"], "credit 0")
        d.state, d.granted, d.max_size, d.t0 = "active", msg["credit"], msg["max_size"], time.monotonic()
        log(self.sid, f"DOWNLOAD_ACCEPT {d.id}: credit {d.granted}, max_size {d.max_size}")
        if d.known and d.size > d.max_size:
            self.dl_end(3, "larger than max_size")
        elif d.size == 0:
            self.dl_end(0, "")

    def on_download_credit(self, msg):
        d = self.dl_get(msg)
        if d is None:
            return
        if d.state != "active":
            self.error(1, 1, msg["op"], "DOWNLOAD_CREDIT before DOWNLOAD_ACCEPT")
        if msg["credit"] == 0:
            self.error(1, 1, msg["op"], "credit 0")
        d.granted += msg["credit"]
        if d.granted - d.sent > U32_MAX or d.granted > P.U64_MAX:
            self.error(1, 1, msg["op"], f"outstanding credit {d.granted - d.sent}")

    def on_download_cancel(self, msg):
        d = self.dl_get(msg)
        if d is None:
            return
        log(self.sid, f"DOWNLOAD_CANCEL {d.id}, reason {P.DL_REASONS.get(msg['reason'], msg['reason'])}")
        self.dl_end(1, "cancelled")

    def dl_ready(self):
        d = self.dl
        return d is not None and d.state == "active" and d.granted > d.sent

    def dl_send(self):
        """One DOWNLOAD_DATA frame, or the end of the download."""
        d = self.dl
        limit = d.fail_at if d.fail_at is not None else d.size
        if d.sent >= limit:
            if d.fail_at is not None:
                self.dl_end(2, "synthetic source failure")
            else:
                self.dl_end(0, "")
            return
        if d.sent >= d.max_size:
            self.dl_end(3, "larger than max_size")
            return
        n = min(DL_CHUNK, self.cmax - 18, d.granted - d.sent, limit - d.sent, d.max_size - d.sent,
                0x10000 - (d.sent & 0xFFFF))
        data = self.download_data(d, d.sent, n)
        self.send(self.frame({"op": P.DOWNLOAD_DATA, "download_id": d.id, "offset": d.sent, "data": data}))
        d.crc = zlib.crc32(data, d.crc)
        d.sent += n
        if d.sent >= limit and d.fail_at is None:
            self.dl_end(0, "")

    def dl_end(self, status, text):
        d = self.dl
        self.send(self.frame({"op": P.DOWNLOAD_END, "download_id": d.id, "status": status,
                              "total": d.sent, "message": text.encode("ascii")}))
        secs = time.monotonic() - d.t0 if d.t0 else 0
        rate = f", {d.sent / secs / 1024:.0f} KiB/s" if secs > 0 else ""
        log(self.sid, f"DOWNLOAD_END {d.id} {P.DL_STATUS[status]}: {d.sent} bytes, "
                      f"CRC-32 {d.crc:08x}, {secs:.1f} s{rate}")
        self.dl = None

    def on_resize(self, msg):
        self.vw, self.vh = msg["width"], msg["height"]
        log(self.sid, f"RESIZE {self.vw}x{self.vh}")
        if self.at >= 0:
            self.show()

    def on_click(self, msg):
        if not self.sent or msg["revision"] != self.sent[0]:
            return
        x, y, layer = msg["x"], msg["y"], msg["layer_id"]
        hit = None
        for o in self.sent[1]:
            if o["op"] == P.INTERACTIVE_REGION and o["parent_id"] == layer:
                bx, by, bw, bh = o["bounds"]
                if bx <= x < bx + bw and by <= y < by + bh:
                    hit = o
        if not hit or not hit["href"]:
            log(self.sid, f"CLICK at {x / 64:.1f},{y / 64:.1f} layer {layer}: no link")
            return
        target = self.link_target(hit)
        if not target:
            log(self.sid, f"CLICK at {x / 64:.1f},{y / 64:.1f} layer {layer}: no destination")
            return
        log(self.sid, f"CLICK: link to {target}")
        self.go(target)

    # documents
    def show(self):
        if self.at != self.shown and self.shown >= 0 and self.last_page is not None \
                and same_document(norm(self.history[self.at][1]), norm(self.history[self.shown][1])):
            self.shown = self.at        # BACK or FORWARD to another fragment of the document shown
            self.show_fragment()
            return
        url = self.history[self.at][0]
        self.shown = self.at
        t0 = time.monotonic()
        page = self.page(url)
        if page is None:
            return
        self.present(page, t0)

    def present(self, page, t0):
        """Sends page as the document of the entry self.shown."""
        url, announced = self.history[self.shown]   # page() may have recorded the final URL
        frames, objs, st = self.build(page, announced)
        data = b"".join(frames)
        self.deliver(url, data)
        self.sent = (self.revision, objs)
        self.last_page = page
        log(self.sid, f"document {self.revision} {announced}: {len(objs)} objects, {len(data)} bytes, "
                      f"{st}, {int((time.monotonic() - t0) * 1000)} ms")

    def build(self, page, announced):
        st = {"registered": 0, "reused": 0, "freed": 0, "placeholders": {}, "encoded": {},
              "masks_dropped": 0, "dropped": 0, "truncated": False}
        objs = [dict(o) for o in page.objects]
        # features and faces
        sticky = {o["object_id"] for o in objs if o["op"] == P.LAYER and o["mode"] == 2}
        if P.F_STICKY not in self.features and sticky:
            objs = [o for o in objs if o["object_id"] not in sticky]
            for o in objs:
                if o["parent_id"] in sticky:
                    o["parent_id"] = 0
        keep = []
        for o in objs:
            op = o["op"]
            if op == P.TEXT and page.fonts[o["font_id"]][0] not in self.faces:
                st["dropped"] += 1
                continue
            im = page.images.get(o["image_id"]) if op in (P.DRAW_IMAGE, P.DRAW_MASK) else None
            c = im.candidate if im is not None else None
            if op == P.DRAW_MASK and (c is None or P.MASK_FEATURE.get(c.fmt) not in self.features):
                st["masks_dropped"] += 1     # 9.9.2: a mask not sent is not drawn
                continue
            if op == P.DRAW_IMAGE and P.F_STRETCH not in self.features and c is not None \
                    and (o["dest"][2] != c.width * 64 or o["dest"][3] != c.height * 64):
                # the client cannot scale it: never omitted silently (9.10.1)
                o = placeholder(o, G.UNAVAILABLE)
            keep.append(o)
        objs = keep
        # document budget (9.8): drop from the bottom. An IMAGE_PLACEHOLDER costs what the
        # DRAW_IMAGE it replaces costs, so this runs before the image decisions.
        height = page.h
        cost = sum(P.document_cost(o) for o in objs)
        if self.budget and cost > self.budget:
            def top(o):
                if o["op"] == P.TEXT:
                    return o["baseline"]
                return (o.get("bounds") or o.get("dest"))[1]
            total, cut = 0, None
            for o in sorted(objs, key=top):
                total += P.document_cost(o)
                if total > self.budget:
                    cut = top(o)
                    break
            gone = {o["object_id"] for o in objs if top(o) >= cut}
            objs = [o for o in objs if o["object_id"] not in gone and o["parent_id"] not in gone]
            height, st["truncated"] = max(64, cut), True
        # images (10.5): the document's images in planner order (IMAGES.md §11.5: glyphs
        # first, then top to bottom, then left to right), planned by the session's planner
        first = {}
        for i, o in enumerate(objs):
            if o["op"] in (P.DRAW_IMAGE, P.DRAW_MASK):
                im = page.images.get(o["image_id"])
                pos = (not (im is not None and im.glyph), o["dest"][1], o["dest"][0], i)
                if o["image_id"] not in first or pos < first[o["image_id"]]:
                    first[o["image_id"]] = pos
        ins = [page.images.get(k) or G.ImageIn(k, None, False, G.UNAVAILABLE)
               for k in sorted(first, key=first.get)]
        self.revision += 1
        plan = self.planner.document(self.revision, ins)
        objs = G.substitute(objs, plan.decisions, P.DRAW_IMAGE, P.DRAW_MASK, P.IMAGE_PLACEHOLDER)
        for what in plan.decisions.values():
            if what[0] == "placeholder":
                name = G.REASONS[what[1]]
                st["placeholders"][name] = st["placeholders"].get(name, 0) + 1
        st["reused"] = sum(1 for r in plan.records if r.get("reason") == "reused")
        pre = [self.frame({"op": P.FREE_IMAGE, "image_id": a[1]}) for a in plan.pre_actions]
        frames = []
        chunk = min(32768, self.cmax - P.HEADER_SIZE - 8)
        for a in plan.actions:
            if a[0] == "free":
                frames.append(self.frame({"op": P.FREE_IMAGE, "image_id": a[1]}))
                continue
            _, iid, im, codec = a
            c = im.candidate
            data = c.data(codec)
            if len(data) != c.size(codec):
                raise AssertionError(f"image {iid}: {len(data)} bytes, candidate says {c.size(codec)}")
            if (codec == E.DEFLATE and not self.policy.deflate) or (codec == E.JPEG and not self.policy.jpeg):
                raise AssertionError(f"image {iid}: codec {codec} not negotiated in this session")
            frames.append(self.frame({"op": P.REGISTER_IMAGE, "image_id": iid, "width": c.width,
                                      "height": c.height, "format": c.fmt, "codec": codec,
                                      "decoded_size": c.s, "encoded_size": len(data)}))
            for off in range(0, len(data), chunk):
                frames.append(self.frame({"op": P.IMAGE_DATA, "image_id": iid, "offset": off,
                                          "data": data[off:off + chunk]}))
            del data
            st["registered"] += 1
            name = E.IMG.CODECS[codec]
            st["encoded"][name] = st["encoded"].get(name, 0) + c.size(codec)
        st["freed"] = len(plan.pre_actions) + sum(1 for a in plan.actions if a[0] == "free")
        # fonts (8.2): session ids, never redefined, at most 64
        fonts_new, out = [], []
        for o in objs:
            if o["op"] == P.TEXT:
                fk = page.fonts[o["font_id"]]
                if fk not in self.fonts:
                    if len(self.fonts) >= P.MAX_FONT_IDS:
                        st["dropped"] += 1
                        continue
                    self.fonts[fk] = len(self.fonts) + 1
                    fonts_new.append(self.frame({"op": P.DEFINE_FONT, "font_id": self.fonts[fk],
                                                 "face_id": fk[0], "size": fk[1], "strike": fk[2],
                                                 "decoration": fk[3]}))
                o["font_id"] = self.fonts[fk]
            enc = self.frame_or_none(o)
            if enc is None:
                if o["op"] in (P.DRAW_IMAGE, P.DRAW_MASK, P.IMAGE_PLACEHOLDER):
                    # never: these frames are far below the smallest max_message (5.6); the
                    # planner's decisions are sent as planned
                    raise AssertionError(f"image record {o['object_id']} over max_message")
                st["dropped"] += 1
                continue
            out.append((o, enc))
        objs = [o for o, _ in out]
        cost = sum(P.document_cost(o) for o in objs)
        width, flags = page.w, 0
        if width > self.vw * 64:
            width, flags = self.vw * 64, 1
        if st["truncated"]:
            flags |= 2
        begin = self.frame({"op": P.BEGIN_DOCUMENT, "revision": self.revision, "width": width,
                            "height": height, "background": page.bg, "flags": flags, "cost": cost,
                            "url": announced.encode("ascii", "replace"), "title": page.title})
        end = self.frame({"op": P.END_DOCUMENT, "revision": self.revision, "object_count": len(objs),
                          "build_ms": 0})
        initial = []
        t = fragment_target(page, announced) if P.F_SCROLL in self.features else None
        if t and t != (0, 0):
            initial = [self.frame({"op": P.SCROLL_TO, "revision": self.revision, "x": t[0], "y": t[1],
                                   "reason": 0, "flags": 0, "url": b""})]
            st["initial"] = f"{t[0] / 64:.0f},{t[1] / 64:.0f}"
        post = [self.frame({"op": P.FREE_IMAGE, "image_id": a[1]}) for a in self.planner.end_document()]
        st["freed"] += len(post)
        st["U"] = f"{self.planner.used()}/{self.limits.image_budget - self.limits.decode_reserve}"
        if plan.pressure:
            st["pressure"] = True
        self.log_images(plan)
        return pre + [begin] + frames + fonts_new + [e for _, e in out] + initial + [end] + post, objs, st

    def log_images(self, plan):
        """The per-image records (D-137 U13), with --log-images."""
        if not getattr(self.a, "log_images", False):
            return
        for r in plan.records:
            if r.get("kind") is None:
                log(self.sid, f"image {r['key']!r}: {r['placeholder']} (not captured)")
                continue
            ch = r.get("chroma")
            log(self.sid, f"image {r['image_id'] or '-'} {r['kind']} {r['w']}x{r['h']} S {r['s']}: "
                          f"L {r['l']} J {r['j']} q {r['q']} {r['sampling']} {r['j_note']}; preferred "
                          f"{r['preferred']} ({r['why']}), chosen {r['chosen']}, {r['reason']}"
                          + (f", {r['placeholder']}" if r["placeholder"] else "")
                          + (" glyph" if r["glyph"] else "") + f", {r['encode_ms']} ms"
                          + (f"; chroma max {ch['max']} p99.9 {ch['p999']} nonzero {ch['nonzero']}"
                             if ch else "")
                          + (f"; est J {r['est_j_ms']['mmx']}/{r['est_j_ms']['scalar']} ms (P233 MMX/scalar)"
                             if r.get("est_j_ms") else ""))

    def frame_or_none(self, o):
        b = P.encode_frame(o)
        return b if len(b) <= self.cmax else None


def placeholder(o, reason):
    """The IMAGE_PLACEHOLDER that replaces a DRAW_IMAGE record (9.10.1): same header and
    destination."""
    p = {k: o[k] for k in G.HEADER_FIELDS if k in o}
    p.update(op=P.IMAGE_PLACEHOLDER, dest=o["dest"], reason=reason)
    return p


def refuse_close(sock, limit=1 << 20, seconds=2.0):
    """After a refusing preamble: the client may already have sent HELLO (6.4), which is
    not read. Closing with unread input makes TCP send a reset, and a client can then lose
    the refusal and its reason. So the sending side is shut down first, and what the client
    sent is read and discarded until it closes, for at most `seconds` and `limit` bytes."""
    deadline = time.monotonic() + seconds
    try:
        sock.shutdown(socket.SHUT_WR)
        while limit > 0:
            left = deadline - time.monotonic()
            if left <= 0 or not select.select([sock], [], [], left)[0]:
                break
            got = sock.recv(min(65536, limit))
            if not got:
                break
            limit -= len(got)
    except OSError:
        pass


class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        srv = self.server
        with srv.lock:
            srv.count += 1
            sid = srv.count
            busy = srv.live >= srv.args.max_sessions
            if not busy:
                srv.live += 1
        sock = self.request
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        sock.settimeout(30.0)          # reads wait in select(); this bounds a stalled write
        log(sid, f"connection from {self.client_address[0]}")
        if busy:
            try:
                sock.recv(8)
                sock.sendall(P.server_preamble(2, P.VERSION[0], P.VERSION[1], b"too many sessions"))
                refuse_close(sock)
            except OSError:
                pass
            log(sid, "refused: SERVER_BUSY")
            return
        session = srv.session_class(sock, sid, srv.args)
        try:
            session.run()
        except Closed as e:
            log(sid, f"closed: {e}")
        except OSError as e:
            log(sid, f"connection lost: {e}")
        except Exception:
            log(sid, "internal error, connection closed:\n" + traceback.format_exc())
        finally:
            try:
                session.close()
            except Exception:
                log(sid, "error while closing the session:\n" + traceback.format_exc())
            with srv.lock:
                srv.live -= 1


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


def add_common_args(ap):
    """The command-line options every server has."""
    ap.add_argument("--plaintext", action="store_true",
                    help="use the development plaintext channel (required: no other channel exists)")
    ap.add_argument("--host", default="127.0.0.1", help="address to listen on (default 127.0.0.1)")
    ap.add_argument("--port", type=int, default=8091, help="port (default 8091, the plaintext port)")
    ap.add_argument("--ping-interval", type=int, default=30)
    ap.add_argument("--write-chunk", type=int, default=0, help="send in pieces of N bytes")
    ap.add_argument("--write-delay", type=int, default=0, help="pause N ms after each piece")
    ap.add_argument("--max-sessions", type=int, default=4)
    ap.add_argument("--offer-timeout", type=int, default=300,
                    help="seconds an unanswered download offer stays open (default 300)")
    ap.add_argument("--no-jpeg", action="store_true",
                    help="never enable IMAGE_JPEG (feature 12): no JPEG image is negotiated or sent")
    ap.add_argument("--image-resize", choices=R.SETTINGS, default="auto",
                    help="adaptive image resolution (D6.2): off; availability (reduce photographs only "
                         "so that an image can be shown at all); balanced or speed (also reduce them "
                         "to bound decode and paint work; speed more); auto (default): balanced on a "
                         "verified native 5-6-5 session (RGB565), availability otherwise. Needs IMAGE_STRETCH")
    ap.add_argument("--log-images", action="store_true",
                    help="log the record of every image of every document (forms, sizes, choice)")


def serve(a, session_class, banner):
    """Checks the channel options and serves until interrupted."""
    if not a.plaintext:
        raise SystemExit("only the development plaintext channel exists: pass --plaintext explicitly "
                         "(isolated development networks only; nothing is encrypted)")
    if a.host in ("0.0.0.0", "::", ""):
        print("warning: listening on all interfaces", file=sys.stderr)
    srv = Server((a.host, a.port), Handler)
    srv.args, srv.lock, srv.count, srv.live = a, threading.Lock(), 0, 0
    srv.session_class = session_class
    print(f"{banner}, development plaintext channel (not encrypted), listening on {a.host}:{a.port}",
          flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
