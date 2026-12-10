"""Synthetic Splitweb server for development and integration tests (2.5c, D-086, D-087).

Usage:
  python3 tools/synthetic/server.py --plaintext [--host 127.0.0.1] [--port 8091]
         [--ping-interval S] [--write-chunk N] [--write-delay MS] [--max-sessions N]
         [--offer-timeout S]

It speaks protocol 0.3, and only 0.3 (PROTOCOL.md 6.2), over the development plaintext channel only (PROTOCOL.md 6.1),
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
  http://workload.invalid/wikipedia, hn, github, g1, discourse
                                       the 2.5b quantitative workloads (D-072)
  http://test.invalid/drop             for tests: the first half of the page's document,
                                       then the connection is closed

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
at most 64 font ids, never redefined; STICKY layers sent as ordinary content and
stretched images dropped when those features are not enabled; frames within the
client's max_message; the image cache managed with FREE_IMAGE, an image that cannot
fit omitted; a document over document_budget truncated from the bottom (TRUNCATED);
a width over the viewport clamped (WIDTH_CLAMPED).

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
import sys
import threading
import time
from pathlib import Path
from types import SimpleNamespace
from urllib.parse import unquote

ROOT = Path(__file__).resolve().parents[2]
for d in ("server", "refclient/v03", "client-win32/tests_v03", "libsplitweb/v03/tests/workloads"):
    sys.path.insert(0, str(ROOT / d))
from splitweb import protocol as P  # noqa: E402
from swcore.session import (FORMATS, DOC_OPS, Page, Session, Closed, encode_pixels,  # noqa: E402
                            log, add_common_args, serve)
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
}
WORKLOADS = ("wikipedia", "hn", "github", "g1", "discourse")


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
        self.page = Page(url.decode("ascii"), title, GS.px(w), GS.px(h), bg, self.fonts, self.images, objs,
                         getattr(self, "anchors", None))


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


class SyntheticSession(Session):
    """The synthetic pages, downloads and test pages over the shared session (D-091)."""

    PEER_NAME = b"splitweb-synthetic 0.3"

    def resolve(self, typed):
        return resolve(typed)

    def no_page(self, typed):
        return f"synthetic server: no page for {typed}"

    def page(self, key):
        return page_for("http://scene.invalid/page" if key in (DROP_URL, SLOW_URL) else key,
                        self.fmt, self.palette)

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


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    add_common_args(ap)
    serve(ap.parse_args(), SyntheticSession, "splitweb synthetic server")


if __name__ == "__main__":
    main()
