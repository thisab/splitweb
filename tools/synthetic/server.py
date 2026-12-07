"""Synthetic Splitweb server for development and integration tests (2.5c, D-086, D-087).

Usage:
  python3 tools/synthetic/server.py --plaintext [--host 127.0.0.1] [--port 8091]
         [--ping-interval S] [--write-chunk N] [--write-delay MS] [--max-sessions N]
         [--minor 0|1] [--offer-timeout S]

It speaks protocol 1.1 (1.0 with --minor 0) over the development plaintext channel only (PROTOCOL.md 6.1),
which must be selected explicitly with --plaintext. It listens on 127.0.0.1:8091 unless
--host and --port say otherwise. 127.0.0.1 is reachable from this machine only: clients
on other machines need --host set to an address of this host that they can reach (on an
isolated network: nothing is encrypted). The client must be set to the same address and
port (client-win32: Settings, Connection, or [network] in SPLITWEB.INI). 8091 is the
development plaintext default; 8090 is reserved for the secure transport, which does not
exist yet. Several instances can run on different ports, for example one with --minor 0
on 8092 next to a 1.1 server on 8091. It has no Chromium, HTML, CSS, JavaScript or website access: it serves the
synthetic pages below, built for each session from what the client negotiated.

Pages (one document each):
  http://scene.invalid/page            the synthetic web page (S09)
  http://scene.invalid/rects, text, layers, tall, images-rgb555, images-pal8,
                      images-rgb888    the rendering scenes (images in the session's
                                       pixel format, whatever the name says)
  http://workload.invalid/wikipedia, hn, github, g1, discourse
                                       the 2.5b quantitative workloads (D-072)
  http://test.invalid/drop             for tests: the first half of the page's document,
                                       then the connection is closed

Addresses without a scheme are looked up with https://, then http:// (D-085); a query
or fragment that names no page of its own is kept in the announced URL. The server
keeps the session's history (NAVIGATE and followed links push, BACK pops), answers
CLICK by hit-testing the regions it sent, and RESIZE by sending the current page again.

For each session it respects the client's capabilities: charset windows-1252 only;
the first of the client's pixel formats it can produce, PAL8 images mapped to the
client's palette; fonts only of faces the client declared (other text is dropped),
at most 64 font ids, never redefined; STICKY layers sent as ordinary content and
stretched images dropped when those features are not enabled; frames within the
client's max_message; the image cache managed with FREE_IMAGE, an image that cannot
fit omitted; a document over document_budget truncated from the bottom (TRUNCATED);
a width over the viewport clamped (WIDTH_CLAMPED).

--write-chunk and --write-delay send in small pieces with pauses, so the client
receives fragmented frames as over a slow link.

Protocol 1.1, when the client offers the features (PROTOCOL.md 10.7, 10.8):
  NAVIGATION_CONTROLS  FORWARD moves forward in the history; RELOAD sends the entry of the
                       last document again (a new revision); STOP abandons a page that is
                       still loading. http://test.invalid/slow takes 5 s to "load" (the S09
                       page then follows), so that STOP and RELOAD have something to stop.
  DOWNLOADS            navigating to an address under http://download.invalid/ offers a
                       file instead of showing a page; the document and the history stay.
                       One download at a time; the client's credit is respected and checked,
                       at most 8 KiB of data per frame, sent only when nothing else waits.
      /size/N          N bytes, size announced          /100mb  100 000 000 bytes
      /unknown/N       N bytes, size not announced      /huge   5 GiB announced
      /fail/N          fails (FAILED) after N bytes     /expire the offer expires after 3 s
      /name/TEXT       100 bytes, TEXT (percent-decoded) suggested as the file name
  The content is a deterministic pattern of the offset; the server logs its CRC-32 and
  throughput when a transfer ends. Unanswered offers expire after --offer-timeout seconds
  (default 300).
"""
import argparse
import select
import socket
import socketserver
import struct
import sys
import threading
import time
import traceback
from collections import OrderedDict
from pathlib import Path
from types import SimpleNamespace
from urllib.parse import unquote, urljoin
import zlib

ROOT = Path(__file__).resolve().parents[2]
for d in ("refclient", "client-win32/tests", "libsplitweb/tests/workloads"):
    sys.path.insert(0, str(ROOT / d))
from splitweb import protocol as P  # noqa: E402
import gen_scenes as GS  # noqa: E402
import gen_workload as GW  # noqa: E402

SERVER_MAX_MESSAGE = 65536
CHARSET = 1                                  # windows-1252
FORMATS = {P.PAL8: "pal8", P.RGB555: "rgb555", P.RGB565: "rgb565", P.RGB888: "rgb888"}
FEATURES = {P.F_STICKY, P.F_STRETCH}
FEATURES_11 = {P.F_NAV, P.F_DOWNLOADS}
SLOW_URL = "http://test.invalid/slow"
SLOW_SECONDS = 5
DL_PREFIX = "http://download.invalid/"
DL_CHUNK = 8192
U32_MAX = 0xFFFFFFFF
DOC_OPS = {P.RECT, P.TEXT, P.DRAW_IMAGE, P.INTERACTIVE_REGION, P.LAYER}
SCENES = {
    "http://scene.invalid/page": lambda s: GS.scene_page(s=s),
    "http://scene.invalid/rects": lambda s: GS.scene_rects(GS.Shots(), s=s),
    "http://scene.invalid/text": lambda s: GS.scene_text(GS.Shots(), s=s),
    "http://scene.invalid/layers": lambda s: GS.scene_layers(GS.Shots(), s=s),
    "http://scene.invalid/tall": lambda s: GS.scene_tall(GS.Shots(), s=s),
    "http://scene.invalid/images-rgb555": lambda s: GS.scene_images(GS.Shots(), "rgb555", "A", s=s),
    "http://scene.invalid/images-pal8": lambda s: GS.scene_images(GS.Shots(), "pal8", "B", s=s),
    "http://scene.invalid/images-rgb888": lambda s: GS.scene_images(GS.Shots(), "rgb888", "C", s=s),
}
WORKLOADS = ("wikipedia", "hn", "github", "g1", "discourse")
log_lock = threading.Lock()


def log(sid, text):
    with log_lock:
        print(f"{time.strftime('%H:%M:%S')} [{sid}] {text}", flush=True)


# ------------------------------------------------------------------- pages

class Page:
    """One document, independent of any session: page-local font and image ids."""

    def __init__(self, url, title, w, h, bg, fonts, images, objects):
        self.url, self.title, self.w, self.h, self.bg = url, title, w, h, bg
        self.fonts = fonts      # local id -> (face, size fx, strike, decoration)
        self.images = images    # local id -> (width, height, data in the page's format)
        self.objects = objects  # object dicts in paint order, local ids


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


class Recorder:
    """The stream interface of gen_scenes.Stream, recording a Page instead of bytes."""

    def __init__(self, fmt, palette):
        self.fmt, self.palette = fmt, palette
        self.fonts, self.font_keys, self.images, self.page = {}, {}, {}, None
        self.out = b""      # gen_scenes returns it; nothing is encoded here

    def font(self, face, size, decoration=0):
        key = (face, GS.px(size), 0, decoration)
        if key not in self.font_keys:
            self.font_keys[key] = len(self.font_keys) + 1
            self.fonts[self.font_keys[key]] = key
        return self.font_keys[key], []

    def image(self, w, h, pixel):
        lid = len(self.images) + 1
        self.images[lid] = (w, h, encode_pixels(w, h, pixel, self.fmt, self.palette))
        return lid, []

    def document(self, w, h, objects, url, bg=GS.WHITE, title=b"scene"):
        objs = [dict(o) for o in objects if o["op"] in DOC_OPS]
        for i, o in enumerate(objs):
            o.setdefault("object_id", i + 1)
            o.setdefault("parent_id", 0)
            o["paint_order"] = i
            o.setdefault("header_flags", 1 if o.get("clip") else 0)
            o.setdefault("clip", None)
        self.page = Page(url.decode("ascii"), title, GS.px(w), GS.px(h), bg, self.fonts, self.images, objs)


class Capture(GW.Gen):
    """gen_workload's generator, keeping its frames instead of encoding them."""

    def __init__(self, fmt, palette):
        a = SimpleNamespace(format=FORMATS[fmt], max_message=65536, image_cache=1 << 40,
                            document_budget=0, palette=palette, backgrounds=False, no_adapt=True)
        super().__init__(a)
        self.frames = []

    def frame(self, msg):
        self.frames.append(msg)


def workload_page(name, fmt, palette):
    g = Capture(fmt, len(palette) or 256)
    g.document(name, GW.load_profiles())
    fonts, images, data, objects, begin = {}, {}, {}, [], None
    for m in g.frames:
        op = m["op"]
        if op == P.DEFINE_FONT:
            fonts[m["font_id"]] = (m["face_id"], m["size"], m["strike"], m["decoration"])
        elif op == P.REGISTER_IMAGE:
            images[m["image_id"]] = (m["width"], m["height"])
            data[m["image_id"]] = bytearray()
        elif op == P.IMAGE_DATA:
            data[m["image_id"]] += m["data"]
        elif op == P.BEGIN_DOCUMENT:
            begin = m
        elif op in DOC_OPS:
            objects.append(dict(m))
    imgs = {k: (w, h, bytes(data[k])) for k, (w, h) in images.items()}
    url = f"http://workload.invalid/{name}"
    return Page(url, begin["title"], begin["width"], begin["height"], begin["background"],
                fonts, imgs, objects)


_pages = {}
_pages_lock = threading.Lock()


def page_for(url, fmt, palette):
    """The page at url for a pixel format and palette, built once per process."""
    key = (url, fmt, tuple(palette))
    with _pages_lock:
        if key not in _pages:
            if url in SCENES:
                r = Recorder(fmt, palette)
                SCENES[url](r)
                _pages[key] = r.page
            else:
                _pages[key] = workload_page(url.rsplit("/", 1)[1], fmt, palette)
        return _pages[key]


DROP_URL = "http://test.invalid/drop"


def known(url):
    return url in (DROP_URL, SLOW_URL) or url.startswith(DL_PREFIX) or url in SCENES or (url.startswith("http://workload.invalid/")
                             and url.rsplit("/", 1)[1] in WORKLOADS)


def resolve(typed):
    """(page URL, announced URL) for an address as the client sent it, or None (D-085)."""
    has_scheme = "://" in typed and typed.split("://", 1)[0].replace("+", "").replace("-", "") \
        .replace(".", "").isalnum()
    for cand in ([typed] if has_scheme else ["https://" + typed, "http://" + typed]):
        base, frag = (cand.split("#", 1) + [None])[:2]
        if known(base):
            return base, cand
        q = base.split("?", 1)[0]
        if known(q):
            return q, cand
    return None


# ----------------------------------------------------------------- downloads

# byte i of every file: a pattern of the offset that changes every 64 KiB, so that
# misplaced data changes the CRC-32 (built from a 64 KiB block and a translation table)
_BASE = bytes(((i * 7 + 1) ^ (i >> 8)) & 0xFF for i in range(65536))
_SHIFT = [bytes((b + 5 * k) & 0xFF for b in range(256)) for k in range(256)]


def pattern(offset, n):
    """n bytes of the content at offset, n <= the distance to the next 64 KiB boundary."""
    i = offset & 0xFFFF
    return _BASE[i:i + n].translate(_SHIFT[(offset >> 16) & 0xFF])


def download_for(url):
    """(file name, size, size announced, fail after, offer expiry) for a download URL, or None."""
    path = url[len(DL_PREFIX):].split("?", 1)[0].split("#", 1)[0]
    kind, _, arg = path.partition("/")
    num = int(arg) if arg.isdigit() else None
    if kind == "size" and num is not None:
        return (f"file-{num}.bin", num, True, None, None)
    if kind == "unknown" and num is not None:
        return (f"stream-{num}.bin", num, False, None, None)
    if kind == "fail" and num is not None:
        return ("broken.bin", num * 2, True, num, None)
    if kind == "100mb":
        return ("synthetic-100mb.bin", 100_000_000, True, None, None)
    if kind == "huge":
        return ("huge.bin", 5 << 30, True, None, None)
    if kind == "expire":
        return ("expire.bin", 1000, True, None, 3)
    if kind == "name":
        return (unquote(arg, encoding="latin-1"), 100, True, None, None)
    return None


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
    def __init__(self, sock, sid, args):
        self.sock, self.sid, self.a = sock, sid, args
        self.inbuf = bytearray()
        self.last_recv = self.last_send = time.monotonic()
        self.revision = 0
        self.fonts = {}                 # (face, size, strike, decoration) -> session font id
        self.cache = OrderedDict()      # (page url, local image id) -> (session id, cost)
        self.used = 0
        self.next_image = 1
        self.history, self.at = [], -1
        self.sent = None                # (revision, objects sent) of the last document
        self.shown = -1                 # history entry of the last document sent
        self.pending = None             # (deadline, entry) of a page still loading
        self.dl = None                  # the open download
        self.dl_last = 0
        self.ping_token = 0
        self.minor = 0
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
        if major != P.VERSION[0]:
            self.send(P.server_preamble(1, P.VERSION[0], P.VERSION[1], b"only protocol 1.x"))
            raise Closed(f"client version {major}.{minor} refused")
        self.minor = min(minor, self.a.minor)
        self.send(P.server_preamble(0, major, self.minor))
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
            if op in P.FEATURE_OF and self.minor < 1:
                self.error(9, 1, op, f"unsupported message 0x{op:04x}")     # as a 1.0 server
            if op not in P.SCHEMAS or op & 0xFF00 not in (0x0000, 0x0100):
                if op & P.OPTIONAL_BIT:
                    continue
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
        self.cmax, self.image_cache, self.budget = lim["max_message"], lim["image_cache"], lim["document_budget"]
        vp = caps[P.T_VIEWPORT][0]
        self.vw, self.vh = vp["width"], vp["height"]
        self.faces = {f["face_id"] for f in caps.get(P.T_FONT, []) if f["charset"] == CHARSET}
        offered = set(caps[P.T_FEATURES][0]["features"]) if P.T_FEATURES in caps else set()
        # 5.9: never a feature defined after the negotiated version
        self.features = sorted(offered & (FEATURES | (FEATURES_11 if self.minor >= 1 else set())))
        self.ping = self.a.ping_interval
        peer = caps.get(P.T_PEER_INFO, [{"name": b"?", "platform": b"?"}])[0]
        log(self.sid, f"protocol 1.{self.minor}; HELLO from {peer['name'].decode('ascii', 'replace')} "
                      f"({peer['platform'].decode('ascii', 'replace')}): viewport {self.vw}x{self.vh}, "
                      f"format {FORMATS[self.fmt]}, max_message {self.cmax}, image_cache {self.image_cache}, "
                      f"document_budget {self.budget}, faces {sorted(self.faces)}, features {self.features}")
        tl = [P.encode_tlv(P.T_FEATURES, {"features": self.features}),
              P.encode_tlv(P.T_PEER_INFO, {"name": b"splitweb-synthetic 0.1", "platform": b"python"})]
        self.send(self.frame({"op": P.HELLO_ACK, "session_id": self.sid, "max_message": SERVER_MAX_MESSAGE,
                              "ping_interval": self.ping, "charset": CHARSET, "pixel_format": self.fmt,
                              "tlvs": tl}))

    def on_ping(self, msg):
        self.send(self.frame({"op": P.PONG, "token": msg["token"]}))

    def on_pong(self, msg):
        pass

    def on_client_error(self, msg):
        code, subj = msg["code"], msg["subject"]
        log(self.sid, f"CLIENT_ERROR {code} subject {subj}: {msg['message'].decode('ascii', 'replace')}")
        if code in (8, 11):     # the image is not registered on the client
            for k, (iid, c) in list(self.cache.items()):
                if iid == subj:
                    del self.cache[k]
                    self.used -= c
        if code == 11 and self.budget:
            self.budget //= 2       # 9.8: half the budget for the rest of the session
        if P.ERROR_CODES.get(code, ("", "", False))[2]:
            raise Closed("fatal CLIENT_ERROR")

    def on_navigate(self, msg):
        typed = msg["url"].decode("cp1252", "replace")
        r = resolve(typed)
        if not r:
            self.error(4, 0, 0, f"synthetic server: no page for {typed}")
            return
        if r[0].startswith(DL_PREFIX):
            self.offer(r[1])
            return
        self.abandon()
        del self.history[self.at + 1:]
        self.history.append(r)
        self.at = len(self.history) - 1
        if r[0] == SLOW_URL:
            self.pending = (time.monotonic() + SLOW_SECONDS, self.at)
            log(self.sid, f"loading {r[1]} ({SLOW_SECONDS} s)")
            return
        self.show()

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
        spec = download_for(url)
        if spec is None:
            self.error(4, 0, 0, f"synthetic server: no file at {url}")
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
        data = pattern(d.sent, n)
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
        target = urljoin(self.history[self.at][1], hit["href"].decode("ascii", "replace"))
        log(self.sid, f"CLICK: link to {target}")
        self.on_navigate({"url": target.encode("cp1252", "replace")})

    # documents
    def show(self):
        url, announced = self.history[self.at]
        self.shown = self.at
        t0 = time.monotonic()
        page = page_for("http://scene.invalid/page" if url in (DROP_URL, SLOW_URL) else url,
                        self.fmt, self.palette)
        frames, objs, st = self.build(page, announced)
        data = b"".join(frames)
        if url == DROP_URL:
            del self.history[self.at]
            self.at -= 1
            self.send(data[:len(data) // 2])
            raise Closed("test page: connection closed inside a document")
        self.send(data)
        self.sent = (self.revision, objs)
        log(self.sid, f"document {self.revision} {announced}: {len(objs)} objects, {len(data)} bytes, "
                      f"{st}, {int((time.monotonic() - t0) * 1000)} ms")

    def build(self, page, announced):
        st = {"registered": 0, "freed": 0, "omitted": 0, "dropped": 0, "truncated": False}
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
            if o["op"] == P.TEXT and page.fonts[o["font_id"]][0] not in self.faces:
                st["dropped"] += 1
                continue
            if o["op"] == P.DRAW_IMAGE and P.F_STRETCH not in self.features:
                w, h, _ = page.images[o["image_id"]]
                if o["dest"][2] != w * 64 or o["dest"][3] != h * 64:
                    st["dropped"] += 1
                    continue
            keep.append(o)
        objs = keep
        # document budget (9.8): drop from the bottom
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
            cost = sum(P.document_cost(o) for o in objs)
        # images: the cache the server manages for the client (10.5)
        frames, fonts_new, need = [], [], []
        for o in objs:
            if o["op"] == P.DRAW_IMAGE and (page.url, o["image_id"]) not in need:
                need.append((page.url, o["image_id"]))
        ids = {}
        for key in need:
            if key in self.cache:
                self.cache.move_to_end(key)
                ids[key] = self.cache[key][0]
                continue
            w, h, data = page.images[key[1]]
            c = P.image_cost(w, h, self.fmt)
            for old in list(self.cache):
                if self.used + c <= self.image_cache:
                    break
                if old in need:
                    continue
                oid, oc = self.cache.pop(old)
                self.used -= oc
                frames.append(self.frame({"op": P.FREE_IMAGE, "image_id": oid}))
                st["freed"] += 1
            if self.used + c > self.image_cache:
                st["omitted"] += 1
                continue
            iid = self.next_image
            self.next_image += 1
            self.cache[key] = (iid, c)
            self.used += c
            ids[key] = iid
            frames.append(self.frame({"op": P.REGISTER_IMAGE, "image_id": iid, "width": w, "height": h,
                                      "format": self.fmt, "data_size": len(data)}))
            chunk = min(32768, self.cmax - P.HEADER_SIZE - 8)
            for off in range(0, len(data), chunk):
                frames.append(self.frame({"op": P.IMAGE_DATA, "image_id": iid, "offset": off,
                                          "data": data[off:off + chunk]}))
            st["registered"] += 1
        # fonts (8.2): session ids, never redefined, at most 64
        out = []
        for o in objs:
            if o["op"] == P.DRAW_IMAGE:
                key = (page.url, o["image_id"])
                if key not in ids:
                    continue
                o["image_id"] = ids[key]
            elif o["op"] == P.TEXT:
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
        self.revision += 1
        begin = self.frame({"op": P.BEGIN_DOCUMENT, "revision": self.revision, "width": width,
                            "height": height, "background": page.bg, "flags": flags, "cost": cost,
                            "url": announced.encode("ascii", "replace"), "title": page.title})
        end = self.frame({"op": P.END_DOCUMENT, "revision": self.revision, "object_count": len(objs),
                          "build_ms": 0})
        return [begin] + frames + fonts_new + [e for _, e in out] + [end], objs, st

    def frame_or_none(self, o):
        b = P.encode_frame(o)
        return b if len(b) <= self.cmax else None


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
            except OSError:
                pass
            log(sid, "refused: SERVER_BUSY")
            return
        try:
            Session(sock, sid, srv.args).run()
        except Closed as e:
            log(sid, f"closed: {e}")
        except OSError as e:
            log(sid, f"connection lost: {e}")
        except Exception:
            log(sid, "internal error, connection closed:\n" + traceback.format_exc())
        finally:
            with srv.lock:
                srv.live -= 1


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--plaintext", action="store_true",
                    help="use the development plaintext channel (required: no other channel exists)")
    ap.add_argument("--host", default="127.0.0.1", help="address to listen on (default 127.0.0.1)")
    ap.add_argument("--port", type=int, default=8091, help="port (default 8091, the plaintext port)")
    ap.add_argument("--ping-interval", type=int, default=30)
    ap.add_argument("--write-chunk", type=int, default=0, help="send in pieces of N bytes")
    ap.add_argument("--write-delay", type=int, default=0, help="pause N ms after each piece")
    ap.add_argument("--max-sessions", type=int, default=4)
    ap.add_argument("--minor", type=int, choices=(0, 1), default=P.VERSION[1],
                    help="highest minor version offered (0 emulates a 1.0 server)")
    ap.add_argument("--offer-timeout", type=int, default=300,
                    help="seconds an unanswered download offer stays open (default 300)")
    a = ap.parse_args()
    if not a.plaintext:
        raise SystemExit("only the development plaintext channel exists: pass --plaintext explicitly "
                         "(isolated development networks only; nothing is encrypted)")
    if a.host in ("0.0.0.0", "::", ""):
        print("warning: listening on all interfaces", file=sys.stderr)
    srv = Server((a.host, a.port), Handler)
    srv.args, srv.lock, srv.count, srv.live = a, threading.Lock(), 0, 0
    print(f"splitweb synthetic server, development plaintext channel (not encrypted), "
          f"listening on {a.host}:{a.port}", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
