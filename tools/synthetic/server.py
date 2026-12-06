"""Synthetic Splitweb server for development and integration tests (2.5c phase B, D-086).

Usage:
  python3 tools/synthetic/server.py --plaintext [--host 127.0.0.1] [--port 8091]
         [--ping-interval S] [--write-chunk N] [--write-delay MS] [--max-sessions N]

It speaks protocol 1.0 over the development plaintext channel only (PROTOCOL.md 6.1),
which must be selected explicitly with --plaintext. It listens on 127.0.0.1 unless
--host names another address; clients on other machines need the host's LAN address
there. It has no Chromium, HTML, CSS, JavaScript or website access: it serves the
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
"""
import argparse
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
from urllib.parse import urljoin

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
    return url == DROP_URL or url in SCENES or (url.startswith("http://workload.invalid/")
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
        self.ping_token = 0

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

    def read(self, n, deadline=None):
        while len(self.inbuf) < n:
            if deadline and time.monotonic() > deadline:
                raise Closed("preamble timeout")
            try:
                got = self.sock.recv(65536)
            except socket.timeout:
                self.idle()
                continue
            if not got:
                raise Closed("connection closed by the client")
            self.inbuf += got
            self.last_recv = time.monotonic()
        out = bytes(self.inbuf[:n])
        del self.inbuf[:n]
        return out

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
        self.send(P.server_preamble(0, major, min(minor, P.VERSION[1])))
        first = True
        while True:
            n, op = struct.unpack("<IH", self.read(6))
            if n + 6 > SERVER_MAX_MESSAGE:
                self.error(2, 1, op, f"frame of {n + 6} bytes")
            payload = self.read(n)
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
        self.features = sorted(offered & FEATURES)
        self.ping = self.a.ping_interval
        peer = caps.get(P.T_PEER_INFO, [{"name": b"?", "platform": b"?"}])[0]
        log(self.sid, f"HELLO from {peer['name'].decode('ascii', 'replace')} "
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
        del self.history[self.at + 1:]
        self.history.append(r)
        self.at = len(self.history) - 1
        self.show()

    def on_back(self, msg):
        if self.at > 0:
            self.at -= 1
            self.show()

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
        t0 = time.monotonic()
        page = page_for("http://scene.invalid/page" if url == DROP_URL else url, self.fmt, self.palette)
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
        sock.settimeout(1.0)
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
