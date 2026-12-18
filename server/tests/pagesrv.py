"""HTTP server for the browsing server's tests: the files of server/tests/pages, plus
  /slow?s=N[&to=PATH]   answers after N seconds (PATH's content, or a short page)
  /redirect?to=URL      302 to URL (relative or absolute)
  /status/N             an error page with status N
  /photo?w=W&h=H&seed=S a deterministic photograph-like PNG (smooth colour fields and
                        noise: the browsing server sends it as JPEG where it may)
  /gallery?set=N        the generated-image gallery page of set N (tests/gallery.py, D8.5)
  /gimg?kind=K&w=W&h=H&seed=S  one generated gallery image (PNG; integer-only, reproducible)
  /count?k=K            counts one hit for K (a page's click counter); /counts?k=K answers the count
Usage (also for the hardware runs): python3 server/tests/pagesrv.py [--port 8097]
It listens on 127.0.0.1 only; the browsing server reaches it with --allow-test-origin."""
import argparse
import functools
import http.server
import math
import os
import threading
import struct
import sys
import time
import zlib
from urllib.parse import parse_qs, urlsplit

COUNTS = {}                 # k -> hits of /count?k=K
COUNTS_LOCK = threading.Lock()
PAGES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "pages")


def _gallery():
    """tests/gallery.py, wherever this module was imported from."""
    here = os.path.dirname(os.path.abspath(__file__))
    if here not in sys.path:
        sys.path.insert(0, here)
    import gallery
    return gallery


@functools.lru_cache(maxsize=64)
def gallery_png(kind, w, h, seed):
    """A gallery image, computed once per process (the same bytes for the same arguments)."""
    return _gallery().image_png(kind, w, h, seed)


GALLERY_FILES = None      # {file name: bytes} when the gallery is served from files


def use_gallery_files(d):
    """Serve the gallery from files written by `gallery.py --write` instead of generating it.
    Every file is read once and checked against index.json; a mismatch raises. Returns
    {file name: sha256}."""
    import hashlib
    import json
    from pathlib import Path
    global GALLERY_FILES
    d = Path(d)
    index = json.loads((d / "index.json").read_text())
    files = {}
    for name, sha in index.items():
        data = (d / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != sha:
            raise ValueError(f"gallery file {name}: SHA-256 differs from index.json")
        files[name] = data
    GALLERY_FILES = files
    return dict(index)


def photo_png(w, h, seed):
    """W x H RGB, the same bytes for the same arguments on every host: smooth colour waves
    and a little noise (at 600 x 450 the server prefers JPEG even for a PAL8 session)."""
    x0 = (seed * 2654435761) & 0xFFFFFFFF
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        cb = 128 + 100 * math.cos(y / 30 - seed)
        for x in range(w):
            x0 = (x0 * 1103515245 + 12345) & 0xFFFFFFFF
            n = (x0 >> 16) % 21 - 10
            r = int(128 + 100 * math.sin(x / 30 + seed)) + n
            g = int(128 + 100 * math.sin((x + y) / 39)) + n
            b = int(cb) - n
            rows += bytes((min(max(r, 0), 255), min(max(g, 0), 255), min(max(b, 0), 255)))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(rows), 6)) + chunk(b"IEND", b""))


class Handler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *a, **k):
        super().__init__(*a, directory=PAGES, **k)

    def log_message(self, *a):
        pass

    def page(self, code, body):
        data = body.encode()
        self.send_response(code)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        u = urlsplit(self.path)
        q = parse_qs(u.query)
        if u.path == "/slow":
            time.sleep(float(q.get("s", ["5"])[0]))
            to = q.get("to", [None])[0]
            if to:
                self.path = to
                return super().do_GET()
            return self.page(200, "<!DOCTYPE html><title>slow page</title><p>The slow page arrived.</p>")
        if u.path in ("/count", "/counts"):
            k = q.get("k", [""])[0]
            with COUNTS_LOCK:
                if u.path == "/count":
                    COUNTS[k] = COUNTS.get(k, 0) + 1
                n = COUNTS.get(k, 0)
            return self.page(200, f"<!DOCTYPE html><title>count</title><p>{n}</p>")
        if u.path == "/redirect":
            self.send_response(302)
            self.send_header("Location", q.get("to", ["/"])[0])
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if u.path == "/photo":
            w, h = (min(max(int(q.get(k, ["64"])[0]), 1), 1024) for k in ("w", "h"))
            data = photo_png(w, h, int(q.get("seed", ["1"])[0]))
            self.send_response(200)
            self.send_header("Content-Type", "image/png")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return
        if u.path == "/gallery":
            gallery = _gallery()
            n = int(q.get("set", ["1"])[0])
            if n not in gallery.SETS:
                return self.page(404, "<!DOCTYPE html><title>no such gallery</title><p>No such set.</p>")
            return self.page(200, gallery.page_html(n))
        if u.path == "/gimg":
            gallery = _gallery()
            kind = q.get("kind", [""])[0]
            w, h = (min(max(int(q.get(k, ["64"])[0]), 1), 1024) for k in ("w", "h"))
            if kind not in gallery.KINDS:
                return self.page(404, "<!DOCTYPE html><title>no such kind</title><p>No such image kind.</p>")
            seed = int(q.get("seed", ["1"])[0])
            if GALLERY_FILES is not None:       # strict: never generated when files are in use
                data = GALLERY_FILES.get(gallery.file_name(kind, w, h, seed))
                if data is None:
                    return self.page(404, "<!DOCTYPE html><title>not in files</title><p>Not in the gallery files.</p>")
            else:
                data = gallery_png(kind, w, h, seed)
            self.send_response(200)
            self.send_header("Content-Type", "image/png")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)
            return
        if u.path.startswith("/status/"):
            code = int(u.path.split("/")[2])
            return self.page(code, f"<!DOCTYPE html><title>status {code}</title><p>Status {code}.</p>")
        return super().do_GET()


def start(port=0):
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler)
    srv.daemon_threads = True
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--port", type=int, default=8097)
    s = start(ap.parse_args().port)
    print(f"test pages on 127.0.0.1:{s.server_address[1]}", flush=True)
    try:
        threading.Event().wait()
    except KeyboardInterrupt:
        pass
