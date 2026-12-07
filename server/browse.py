"""Splitweb browsing server (milestone 2, phase 1): real websites rendered by Chromium.

Usage (from the repository root, after the installation in docs/RUNNING.md):
  .venv/bin/python server/browse.py --plaintext [--host ADDRESS] [--port 8091]

Each client session gets its own sandboxed Chromium (Playwright's headless shell) with a
temporary profile and a viewport equal to the client's, behind its own network guard
(D-092). An address typed in the client is loaded, converted to a protocol document
(server/browsing/convert.py) and sent through the shared session (server/swcore).
RESIZE lays the same page out again at the new size without reloading it.

Phase 1 limits: links are drawn but not clickable; no dynamic updates, forms or
downloads; characters outside windows-1252 become "?"; CSS background images are not
drawn. Before accepting connections the server checks its prerequisites (Liberation
fonts, Chromium starting with its sandbox, renderers sandboxed) and exits with a message
if one is missing.
"""
import argparse
import select
import sys
import time
from pathlib import Path
from urllib.parse import urlsplit, urlunsplit

sys.path.insert(0, str(Path(__file__).resolve().parent))

from swcore.session import Closed, Session, add_common_args, log, serve  # noqa: E402
from browsing.worker import same_document  # noqa: E402
from browsing.netguard import Policy  # noqa: E402

LOAD_TIMEOUT_MS = 30000



def parse_origin(s):
    host, _, port = s.rpartition(":")
    if not host or not port.isdigit():
        raise argparse.ArgumentTypeError("expected ADDRESS:PORT, for example 127.0.0.1:8000")
    return host.strip("[]"), int(port)


class BrowseSession(Session):
    """A client session of the browsing server. The session history (swcore) is the
    only history; Chromium's own is not used: every load is a fresh navigation of the
    entry's URL (D-094). Chromium runs on the session's worker thread
    (browsing/worker.py); a request in progress is self.job, and its result is used only
    if its generation is still current."""
    PEER_NAME = b"splitweb-browse"

    def __init__(self, sock, sid, args):
        super().__init__(sock, sid, args)
        self.worker = None
        self.gen = 0
        self.job = None             # {gen, index, new, t0} of the request in progress
        self.reloading = False
        self.loads = 0
        self.alt = {}               # https key -> http alternative for addresses typed without a scheme
        self.links = {}             # target_node -> URL, of the document shown
        self.last_page = None       # the page of the document shown (fragment navigation)
        self.shown_size = None      # (w, h) the document shown was laid out for

    # ----------------------------------------------------------- hooks
    def after_hello(self):
        from browsing.worker import Worker
        args = (self.fonts_db(), self.face_info, self.fmt, self.palette, self.image_cache)
        self.worker = Worker(self.sid, self.a, lambda: (self.vw, self.vh), args,
                             lambda: self.gen, lambda s: log(self.sid, s))
        self.worker.start()
        self.worker.ready.wait(120)
        if self.worker.browser is None:
            raise Closed(f"Chromium did not start: {self.worker.start_error}")
        b = self.worker.browser
        log(self.sid, f"Chromium started in {b.startup_ms} ms "
                      f"(viewport {self.vw}x{self.vh}, {b.memory_kib() // 1024} MB resident)")

    def resolve(self, typed):
        """http and https only. An address without a scheme is tried with https, then
        http (D-085). Where it may go is decided per request by the network guard."""
        t = typed.strip()
        if not t or any(c in t for c in " \t\r\n"):
            return None
        scheme, sep, rest = t.partition("://")
        if sep:
            if scheme.lower() not in ("http", "https") or not rest:
                return None
            return t, t
        key = "https://" + t
        self.alt[key] = "http://" + t
        return key, key

    def no_page(self, typed):
        return f"cannot open {typed}: only http:// and https:// addresses"

    def link_target(self, region):
        """The full URL of the clicked link (the region's href is for display only)."""
        return self.links.get(region["target_node"])

    def go(self, typed):
        """A typed address or a link. The address of the document shown reloads it; a
        fragment of it is a new entry without reloading (D-094)."""
        r = self.resolve(typed)
        if r and self.shown >= 0 and self.last_page is not None:
            target = norm(r[0])
            current = norm(self.history[self.shown][1])
            if target == current and "#" not in r[0]:
                log(self.sid, f"{r[0]}: the address shown, reloaded")
                self.on_reload({})
                return
            if same_document(target, current) and "#" in r[0]:
                self.abandon()
                if target == current:
                    log(self.sid, f"{r[0]}: the fragment shown, nothing to do")
                    return
                del self.history[self.shown + 1:]
                self.history.append((r[0], r[0]))
                self.at = self.shown = len(self.history) - 1
                log(self.sid, f"{r[0]}: fragment of the document shown, not reloaded "
                              f"(the client cannot be scrolled to it)")
                self.present(self.last_page, time.monotonic())
                return
        super().go(typed)

    def open_entry(self, r):
        self.request(self.at, new=True)

    def show(self):
        """BACK, FORWARD, RELOAD, RESIZE: (re)load the entry self.at on the worker."""
        idx = self.at
        url = self.history[idx][1]
        if not self.reloading and self.last_page is not None and self.shown >= 0 \
                and same_document(url, self.history[self.shown][1]) \
                and norm(url) != norm(self.history[self.shown][1]):
            self.shown = idx        # another fragment of the document shown
            self.present(self.last_page, time.monotonic())
            return
        self.request(idx, new=False)

    def on_reload(self, msg):
        self.reloading = True
        super().on_reload(msg)
        self.reloading = False

    def on_resize(self, msg):
        self.vw, self.vh = msg["width"], msg["height"]
        log(self.sid, f"RESIZE {self.vw}x{self.vh}")
        if self.job:
            # coalesced: the worker lays the page out again at the newest size before
            # posting, and tick() checks the result's size (D-097)
            return
        if self.shown >= 0 and self.shown_size == (self.vw, self.vh):
            log(self.sid, "RESIZE: the document shown is already laid out for this size")
            return
        if self.shown >= 0:
            self.at = self.shown
            self.request(self.shown, new=False)

    def on_stop(self, msg):
        if self.job:
            log(self.sid, f"STOP: abandoned {self.history[self.job['index']][1]}")
        else:
            log(self.sid, "STOP: nothing in progress")
        self.abandon()

    def abandon(self):
        """Abandons the request in progress: its result will be discarded, the browser's
        connections are cut, and a new entry it was loading is removed."""
        if not self.job:
            return
        job, self.job = self.job, None
        self.gen += 1
        self.worker.interrupt()
        if job["new"] and job["index"] < len(self.history):
            del self.history[job["index"]:]
        self.at = self.shown if 0 <= self.shown < len(self.history) else len(self.history) - 1

    def request(self, idx, new):
        if self.job:
            self.abandon()
        self.gen += 1
        key, url = self.history[idx]
        referer = self.history[self.shown][1] if new and self.shown >= 0 else None
        self.job = {"gen": self.gen, "index": idx, "new": new, "t0": time.monotonic()}
        self.at = idx
        self.worker.submit({"gen": self.gen, "url": url, "alt": self.alt.get(url),
                            "reload": self.reloading, "referer": referer})

    def tick(self):
        super().tick()
        if self.worker is None:
            return
        for res in self.worker.take():
            if not self.job or res.gen != self.job["gen"]:
                continue        # abandoned: never replaces a newer document
            job, self.job = self.job, None
            idx = job["index"]
            if not res.error and res.size is not None and res.size != (self.vw, self.vh):
                # laid out for a size the client no longer has: never shown; the same
                # entry is laid out again (its effective URL, so no new load)
                log(self.sid, f"result for {res.size[0]}x{res.size[1]} discarded: the viewport is "
                              f"now {self.vw}x{self.vh}")
                self.history[idx] = (res.url, res.url)
                self.gen += 1
                self.job = {"gen": self.gen, "index": idx, "new": job["new"], "t0": job["t0"]}
                self.worker.submit({"gen": self.gen, "url": res.url, "alt": None,
                                    "reload": False, "referer": None})
                continue
            if res.error:
                from browsing.convert import message_page
                page = message_page(self.fonts_db(), self.face_info, f"error:{self.next_key()}",
                                    self.vw, "The page could not be loaded",
                                    [self.history[idx][1], res.error])
                self.last_page = None
            else:
                page = res.page
                self.history[idx] = (res.url, res.url)      # the effective URL
                self.last_page = page
            self.at = self.shown = idx
            self.shown_size = res.size if not res.error else (self.vw, self.vh)
            self.links = getattr(page, "links", {})
            self.present(page, job["t0"])

    def poll(self, timeout):
        """Waits for the client or for the worker's results."""
        if self.worker is None:
            return super().poll(timeout)
        r, _, _ = select.select([self.sock, self.worker.wake_r], [], [], timeout)
        if self.sock in r:
            super().poll(0)
        else:
            self.idle()

    def close(self):
        if self.worker:
            self.gen += 1
            alive = self.worker.stop()
            log(self.sid, "Chromium closed" + (f"; processes still alive: {alive}" if alive else ""))
            self.worker = None

    # ----------------------------------------------------------- helpers
    def next_key(self):
        """A key for a page the server builds itself (error documents)."""
        self.loads += 1
        return self.loads

    _fonts = None

    @classmethod
    def fonts_db(cls):
        if cls._fonts is None:
            from browsing.fonts import Fonts
            cls._fonts = Fonts()
        return cls._fonts


def norm(url):
    """A URL for comparison: lower-case scheme and host, "/" for an empty path."""
    p = urlsplit(url)
    return urlunsplit((p.scheme.lower(), p.netloc.lower(), p.path or "/", p.query, p.fragment))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    add_common_args(ap)
    ap.add_argument("--load-timeout", type=int, default=LOAD_TIMEOUT_MS // 1000,
                    help="seconds to wait for a page's load event (default 30)")
    ap.add_argument("--allow-test-origin", type=parse_origin, action="append", default=[],
                    metavar="ADDRESS:PORT",
                    help="testing only: also allow this exact non-public address and port "
                         "(local test pages); never needed to browse websites")
    a = ap.parse_args()
    a.policy = Policy(a.allow_test_origin)
    from browsing.chromium import preflight
    from browsing.fonts import Fonts
    missing = Fonts().missing()
    if missing:
        sys.exit(f"splitweb browse: the Liberation fonts are not installed ({', '.join(missing)}). "
                 f"See docs/RUNNING.md, \"Browsing server\".")
    ok, msg = preflight()
    if not ok:
        sys.exit(f"splitweb browse: {msg}")
    print(f"splitweb browse: {msg}", flush=True)
    if a.allow_test_origin:
        print("splitweb browse: TEST ORIGINS ALLOWED: "
              + ", ".join(f"{h}:{p}" for h, p in a.allow_test_origin), flush=True)
    serve(a, BrowseSession, "splitweb browsing server")


if __name__ == "__main__":
    main()
