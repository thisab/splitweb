"""Synthetic Splitweb server for development and integration tests (2.5c, D-086, D-087).

Usage:
  python3 tools/synthetic/server.py --plaintext [--host 127.0.0.1] [--port 8091]
         [--ping-interval S] [--write-chunk N] [--write-delay MS] [--max-sessions N]
         [--offer-timeout S]

It speaks protocol 0.4, and only 0.4 (PROTOCOL.md 6.2), over the development plaintext channel only (PROTOCOL.md 6.1),
which must be selected explicitly with --plaintext. It listens on 127.0.0.1:8091 unless
--host and --port say otherwise. 127.0.0.1 is reachable from this machine only: clients
on other machines need --host set to an address of this host that they can reach (on an
isolated network: nothing is encrypted). The client must be set to the same address and
port (client-win32: Settings, Connection, or [network] in SPLITWEB.INI). 8091 is the
development plaintext default; 8090 is reserved for the secure transport, which does not
exist yet. Several instances can run on different ports. It has no Chromium, HTML, CSS, JavaScript or website access: it serves the
synthetic pages below, built for each session from what the client negotiated.

Pages (one document each):
  http://scene.invalid/page            the synthetic web page (S09)
  http://scene.invalid/sections        five sections with fragment targets #s1..#s5 and
                                       #end, and links to them, to #top and to #missing
  http://scene.invalid/rects, text, layers, tall, images-rgb555, images-pal8,
                      images-rgb888    the rendering scenes (images in the session's
                                       pixel format, whatever the name says)
  http://scene.invalid/masks, codecs   coverage masks (S10) and the image codecs and
                                       placeholders (S11) of protocol 0.4
  http://workload.invalid/wikipedia, hn, github, g1, discourse
                                       the 2.5b quantitative workloads (D-072)
  http://test.invalid/drop             for tests: the first half of the page's document,
                                       then the connection is closed
  http://test.invalid/end, end-later, reset
                                       for tests of the connection's end (D8.2): the page's
                                       whole document, then the connection is closed
                                       gracefully at once (end) or after 1 s (end-later),
                                       or reset after 1 s (reset: an abortive close)
  http://test.invalid/photos, photos2  for tests: photograph-like images (JPEG candidates),
                                       the two pages sharing one image; wide: an image
                                       wider than JPEG allows (4096); many: 40 small images;
                                       photo-large: one 560 x 480 photograph (its PAL8
                                       size, above 256 KiB, gets JPEG q50, where JPEG is
                                       chosen; the smaller ones are DEFLATE in PAL8);
                                       corrupt: an image the client cannot decode (its
                                       DECODE_FAILED report), next to a good one

Addresses without a scheme are looked up with https://, then http:// (D-085); a query
or fragment that names no page of its own is kept in the announced URL. With
SCROLL_POSITION (D-115), a page opened with a fragment that has a target starts there
(INITIAL), and a link, address, BACK or FORWARD to another fragment of the document shown
scrolls to it (FRAGMENT) instead of sending the document again. The server
keeps the session's history (NAVIGATE and followed links push, BACK pops), answers
CLICK by hit-testing the regions it sent, and RESIZE by sending the current page again.

For each session it respects the client's capabilities: charset windows-1252 only;
the first of the client's pixel formats it can produce, PAL8 images mapped to the
client's palette; fonts only of faces the client declared (other text is dropped),
at most 64 font ids, never redefined; STICKY layers sent as ordinary content, and
stretched images as IMAGE_PLACEHOLDER, when those features are not enabled; frames within
the client's max_message; images encoded by the server policy (docs/IMAGES.md §11: RAW,
DEFLATE, JPEG as enabled; masks lossless, sent only with features 9 and 10) and placed
within the client's image limits by the shared planner (PROTOCOL.md 10.5), an image that
is not sent drawn as IMAGE_PLACEHOLDER; a document over document_budget truncated from the
bottom (TRUNCATED); a width over the viewport clamped (WIDTH_CLAMPED).

Image sources (D-137 U16): scene pixel functions evaluated to 8-bit RGB; workload images
generated in the session format and widened to 8-bit RGB (PROTOCOL.md 4.7); masks as their
packed bytes; the JPEG of scene S11 decoded and encoded again by the policy. Candidates are
encoded in the session thread (this server has no worker thread), once per content, in a
per-session store (D-137 U7). --first-image-id starts the session's image ids higher (tests
of id exhaustion, D-137 U14).

--write-chunk and --write-delay send in small pieces with pauses, so the client
receives fragmented frames as over a slow link.

Navigation controls (always, PROTOCOL.md 10.7) and downloads (when the client offers the
feature, 10.8):
  FORWARD, RELOAD, STOP  FORWARD moves forward in the history; RELOAD sends the entry of the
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
import socket
import struct
import sys
import threading
import time
import zlib
from pathlib import Path
from types import SimpleNamespace
from urllib.parse import unquote

ROOT = Path(__file__).resolve().parents[2]
for d in ("server", "refclient", "client-win32/tests", "libsplitweb/tests/workloads"):
    sys.path.insert(0, str(ROOT / d))
from swcore.ref04 import IMG, P  # noqa: E402
from swcore.session import (FEATURES, FORMATS, DOC_OPS, Page, Session, Closed,  # noqa: E402
                            log, add_common_args, serve)
from swcore import imgplan as G, imgsrc as S  # noqa: E402
import gen_scenes as GS  # noqa: E402
import gen_workload as GW  # noqa: E402

SLOW_URL = "http://test.invalid/slow"
SLOW_SECONDS = 5
DL_PREFIX = "http://download.invalid/"
DL_CHUNK = 8192
SCENES = {
    "http://scene.invalid/page": lambda s: GS.scene_page(s=s),
    "http://scene.invalid/sections": lambda s: GS.scene_sections(s=s),
    "http://scene.invalid/rects": lambda s: GS.scene_rects(GS.Shots(), s=s),
    "http://scene.invalid/text": lambda s: GS.scene_text(GS.Shots(), s=s),
    "http://scene.invalid/layers": lambda s: GS.scene_layers(GS.Shots(), s=s),
    "http://scene.invalid/tall": lambda s: GS.scene_tall(GS.Shots(), s=s),
    "http://scene.invalid/images-rgb555": lambda s: GS.scene_images(GS.Shots(), "rgb555", "A", s=s),
    "http://scene.invalid/images-pal8": lambda s: GS.scene_images(GS.Shots(), "pal8", "B", s=s),
    "http://scene.invalid/images-rgb888": lambda s: GS.scene_images(GS.Shots(), "rgb888", "C", s=s),
    "http://scene.invalid/masks": lambda s: GS.scene_masks(s=s),
    "http://scene.invalid/codecs": lambda s: GS.scene_codecs(GS.Shots(), s=s),
}
WORKLOADS = ("wikipedia", "hn", "github", "g1", "discourse")


class Source:
    """An image of a synthetic page, independent of any session (D-137 U16): an 8-bit RGB
    Pillow image, or a mask's packed bytes. A corrupt source (test pages only) is sent as a
    DEFLATE form that inflates to half its decoded size: valid at registration, a decoding
    failure in the client (PROTOCOL.md 9.4.3)."""

    def __init__(self, key, img=None, mask=None, corrupt=False):
        self.key, self.img, self.mask = key, img, mask      # mask: (format, w, h, bytes)
        self.corrupt = corrupt


class Recorder:
    """The stream interface of gen_scenes.Stream, recording a page of sources instead of
    bytes. Image ids are content keys (D-137 U8)."""

    def __init__(self):
        self.fonts, self.font_keys, self.sources, self.page = {}, {}, {}, None
        self.out = b""      # gen_scenes returns it; nothing is encoded here

    def font(self, face, size, decoration=0):
        key = (face, GS.px(size), 0, decoration)
        if key not in self.font_keys:
            self.font_keys[key] = len(self.font_keys) + 1
            self.fonts[self.font_keys[key]] = key
        return self.font_keys[key], []

    def rgb(self, img):
        key = S.pixel_key(img)
        self.sources.setdefault(key, Source(key, img=img))
        return key, []

    def image(self, w, h, pixel, codec=IMG.RAW):
        """A scene image: its pixel function evaluated to 8-bit RGB; the codec the scene names
        is the server's choice now (IMAGES.md §11)."""
        return self.rgb(S.rgb_from_function(w, h, pixel))

    def jpeg(self, w, h, data):
        """U16: a scene's fixed JPEG, decoded here and encoded again by the policy (D-120)."""
        import io
        from PIL import Image
        img = Image.open(io.BytesIO(data)).convert("RGB")
        if img.size != (w, h):
            raise ValueError(f"scene JPEG is {img.size}, the scene says {(w, h)}")
        return self.rgb(img)

    def mask(self, fmt, w, h, value, codec=IMG.RAW):
        stride = P.image_stride(w, fmt)
        data = bytearray(stride * h)
        for y in range(h):
            for x in range(w):
                v = value(x, y)
                if fmt == P.MASK1:
                    data[y * stride + x // 8] |= v << (7 - x % 8)
                else:
                    data[y * stride + x // 4] |= v << (6 - 2 * (x % 4))
        key = S.content_key(S.MASK_KIND[fmt], w, h, bytes(data))
        self.sources.setdefault(key, Source(key, mask=(fmt, w, h, bytes(data))))
        return key, []

    def document(self, w, h, objects, url, bg=GS.WHITE, title=b"scene"):
        objs = [dict(o) for o in objects if o["op"] in DOC_OPS]
        for i, o in enumerate(objs):
            o.setdefault("object_id", i + 1)
            o.setdefault("parent_id", 0)
            o["paint_order"] = i
            o.setdefault("header_flags", 1 if o.get("clip") else 0)
            o.setdefault("clip", None)
        self.page = Page(url.decode("ascii"), title, GS.px(w), GS.px(h), bg, self.fonts, self.sources, objs,
                         getattr(self, "anchors", None))


class Capture(GW.Gen):
    """gen_workload's generator, keeping its frames instead of encoding them."""

    def __init__(self, fmt, palette):
        a = SimpleNamespace(format=FORMATS[fmt], max_message=65536, image_budget=1 << 40,
                            document_budget=0, palette=palette, backgrounds=False, no_adapt=True)
        super().__init__(a)
        self.frames = []

    def frame(self, msg):
        self.frames.append(msg)


def workload_page(name, fmt, palette):
    """A workload page (D-072) with its images widened from the session format to 8-bit RGB
    sources (D-137 U16)."""
    g = Capture(fmt, len(palette) or 256)
    g.document(name, GW.load_profiles())
    fonts, sizes, data, objects, begin = {}, {}, {}, [], None
    for m in g.frames:
        op = m["op"]
        if op == P.DEFINE_FONT:
            fonts[m["font_id"]] = (m["face_id"], m["size"], m["strike"], m["decoration"])
        elif op == P.REGISTER_IMAGE:
            sizes[m["image_id"]] = (m["width"], m["height"])
            data[m["image_id"]] = bytearray()
        elif op == P.IMAGE_DATA:
            data[m["image_id"]] += m["data"]
        elif op == P.BEGIN_DOCUMENT:
            begin = m
        elif op in DOC_OPS:
            objects.append(dict(m))
    sources, keys = {}, {}
    for i, (w, h) in sizes.items():
        img = S.rgb_from_packed(w, h, data[i], fmt, palette)
        keys[i] = S.pixel_key(img)
        sources.setdefault(keys[i], Source(keys[i], img=img))
    for o in objects:
        if o["op"] == P.DRAW_IMAGE:
            o["image_id"] = keys[o["image_id"]]
    url = f"http://workload.invalid/{name}"
    return Page(url, begin["title"], begin["width"], begin["height"], begin["background"],
                fonts, sources, objects)


_pages = {}
_pages_lock = threading.Lock()


def page_for(url, fmt, palette):
    """The page at url with its image sources, built once per process (the workloads' images
    depend on the format and palette they are generated in)."""
    shared = url in SCENES or url in TEST_PAGES      # sources independent of the format
    key = (url, 0 if shared else fmt, () if shared else tuple(palette))
    with _pages_lock:
        if key not in _pages:
            if url in SCENES:
                r = Recorder()
                SCENES[url](r)
                _pages[key] = r.page
            elif url in TEST_PAGES:
                _pages[key] = test_page(url)
            else:
                _pages[key] = workload_page(url.rsplit("/", 1)[1], fmt, palette)
        return _pages[key]


def session_page(src, store, limits):
    """The Page of a source page for one session: its images as planner inputs, encoded by the
    session's store (D-137 U7). With no room at all (A - R = 0, U6 C1) nothing is encoded and
    every image is TOO_LARGE; an image no form of which could be eligible is not encoded."""
    images = {}
    for key, so in src.images.items():
        if not limits.capture_needed:
            images[key] = G.ImageIn(key, None, False, G.TOO_LARGE)
            continue
        if so.img is not None:
            w, h, fmt = so.img.width, so.img.height, store.policy.fmt
        else:
            fmt, w, h, _ = so.mask
        if S.E.hopeless(w, h, fmt, limits.per_image):
            images[key] = G.ImageIn(key, None, False, G.TOO_LARGE)
        elif so.corrupt:
            images[key] = (G.ImageIn(key, corrupt_candidate(w, h, fmt)) if store.policy.deflate
                           else G.ImageIn(key, None, False, G.TOO_LARGE))
        elif so.img is not None:
            images[key] = G.ImageIn(key, store.pixel(key, so.img))
        else:
            images[key] = G.ImageIn(key, store.mask(key, w, h, fmt, so.mask[3]))
    store.page_done()
    page = Page(src.url, src.title, src.w, src.h, src.bg, src.fonts, images, src.objects, src.anchors)
    return page


DROP_URL = "http://test.invalid/drop"
END_URL = "http://test.invalid/end"
END_LATER_URL = "http://test.invalid/end-later"
RESET_URL = "http://test.invalid/reset"
CLOSE_LATER_SECONDS = 1.0
CLOSING_URLS = (END_URL, END_LATER_URL, RESET_URL)
CORRUPT_URL = "http://test.invalid/corrupt"


def corrupt_candidate(w, h, fmt):
    """A DEFLATE-only candidate whose stream is well formed but holds half the image: the
    client accepts its registration and fails to decode it (DECODE_FAILED). Never cached: the
    session's planner remembers the failure by content (D-137 U15). Without DEFLATE in the
    session the image has no eligible form: session_page makes it TOO_LARGE."""
    s = P.image_stride(w, fmt) * h
    data = zlib.compress(bytes(s // 2), 9)
    return S.E.Candidate("pixel", w, h, fmt, s, {S.E.DEFLATE: data})


def photo(w, h, seed):
    """A deterministic photograph-like image: smooth colour fields, texture and noise."""
    import numpy as np
    from PIL import Image
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:h, 0:w].astype(np.float64)
    c = [128 + 90 * np.sin(x / (17 + 13 * k + seed % 7) + y / (23 + 5 * k)) for k in range(3)]
    a = np.stack(c, axis=-1) + rng.normal(0, 14, (h, w, 3))
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGB")


# url -> [(seed, w, h, x, y)]: one DRAW_IMAGE each, on a white page 800 px wide
TEST_PAGES = {
    "http://test.invalid/photos": [(1, 320, 200, 10, 10), (2, 200, 150, 340, 10), (3, 180, 180, 560, 10),
                                   (4, 400, 300, 10, 230), (5, 240, 180, 420, 230), (6, 360, 240, 10, 560)],
    "http://test.invalid/photos2": [(11, 300, 220, 10, 10), (12, 220, 160, 320, 10), (13, 400, 260, 10, 250),
                                    (2, 200, 150, 420, 250), (14, 380, 260, 10, 540)],
    "http://test.invalid/wide": [(21, 4200, 24, 0, 10), (22, 64, 48, 10, 60)],
    "http://test.invalid/many": [(100 + k, 24, 24, 10 + 30 * (k % 20), 10 + 30 * (k // 20)) for k in range(40)],
    # the smallest photograph size with q 50 in PAL8 (S > 256 KiB, IMAGES.md 11.2): L > 4 J there,
    # so a PAL8 session gets JPEG by the unchanged preference (11.3); the next unused seed
    "http://test.invalid/photo-large": [(41, 560, 480, 10, 10)],
    # seed < 0: a corrupt image (Source.corrupt), next to a good one
    CORRUPT_URL: [(-31, 120, 90, 10, 10), (32, 120, 90, 150, 10)],
}


def test_page(url):
    sources, objs = {}, []
    for seed, w, h, x, y in TEST_PAGES[url]:
        img = photo(w, h, abs(seed))
        key = S.pixel_key(img)
        sources.setdefault(key, Source(key, img=img, corrupt=seed < 0))
        objs.append({"op": P.DRAW_IMAGE, "image_id": key, "dest": (x * 64, y * 64, w * 64, h * 64)})
    width = max(800, max(x + w for _, w, _, x, _ in TEST_PAGES[url]))
    height = max(y + h for _, _, h, _, y in TEST_PAGES[url]) + 20
    objs.insert(0, GS.rect(0, 0, width, height, (255, 255, 255)))
    for i, o in enumerate(objs):
        o.update(object_id=i + 1, parent_id=0, paint_order=i, header_flags=0, clip=None)
    return Page(url, url.rsplit("/", 1)[1].encode(), width * 64, height * 64, (255, 255, 255), {},
                sources, objs)


def known(url):
    return url in (DROP_URL, SLOW_URL) + CLOSING_URLS or url.startswith(DL_PREFIX) or url in SCENES or url in TEST_PAGES or (url.startswith("http://workload.invalid/")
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


class SyntheticSession(Session):
    """The synthetic pages, downloads and test pages over the shared session (D-091)."""

    PEER_NAME = b"splitweb-synthetic 0.4"
    FEATURES = FEATURES | {P.F_MASKS, P.F_MASKS_2BPP}

    def resolve(self, typed):
        return resolve(typed)

    def no_page(self, typed):
        return f"synthetic server: no page for {typed}"

    def after_hello(self):
        self.store = S.CandidateStore(self.policy, self.limits)

    def page(self, key):
        src = page_for("http://scene.invalid/page" if key in (DROP_URL, SLOW_URL) + CLOSING_URLS else key,
                       self.fmt, self.palette)
        return session_page(src, self.store, self.limits)

    def close(self):
        if hasattr(self, "store"):
            st = self.store.stats
            log(self.sid, f"candidate store: {st['encoded']} images encoded in {st['encode_ms']:.0f} ms, "
                          f"{st['hits']} reused, {st['evicted']} evicted, {st['pruned_bytes']} bytes pruned; "
                          f"planner {self.planner.stats}")
            self.store.clear()

    def is_download(self, key):
        return key.startswith(DL_PREFIX)

    def download_spec(self, url):
        return download_for(url)

    def download_data(self, d, offset, n):
        return pattern(offset, n)

    def open_entry(self, r):
        if r[0] == SLOW_URL:
            self.pending = (time.monotonic() + SLOW_SECONDS, self.at)
            log(self.sid, f"loading {r[1]} ({SLOW_SECONDS} s)")
            return
        self.show()

    def deliver(self, key, data):
        if key == DROP_URL:
            del self.history[self.at]
            self.at -= 1
            self.send(data[:len(data) // 2])
            raise Closed("test page: connection closed inside a document")
        self.send(data)
        if key in CLOSING_URLS:
            if key != END_URL:
                time.sleep(CLOSE_LATER_SECONDS)
            if key == RESET_URL:
                # SO_LINGER with a zero interval: close() resets the connection, no FIN first
                self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
                self.sock.close()
                raise Closed("test page: connection reset after the document")
            raise Closed("test page: connection closed after the document")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    add_common_args(ap)
    ap.add_argument("--first-image-id", type=int, default=1,
                    help="the first image id of each session (tests of id exhaustion)")
    serve(ap.parse_args(), SyntheticSession, "splitweb synthetic server")


if __name__ == "__main__":
    main()
