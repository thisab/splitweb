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
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from swcore.session import Session, add_common_args, log, serve  # noqa: E402
from browsing.netguard import Policy  # noqa: E402

LOAD_TIMEOUT_MS = 30000
SETTLE_MAX_MS = 3000


def own_rss_kib():
    with open("/proc/self/status") as f:
        for line in f:
            if line.startswith("VmRSS:"):
                return int(line.split()[1])
    return 0


def parse_origin(s):
    host, _, port = s.rpartition(":")
    if not host or not port.isdigit():
        raise argparse.ArgumentTypeError("expected ADDRESS:PORT, for example 127.0.0.1:8000")
    return host.strip("[]"), int(port)


class BrowseSession(Session):
    PEER_NAME = b"splitweb-browse"

    def __init__(self, sock, sid, args):
        super().__init__(sock, sid, args)
        self.browser = None
        self.loaded = None          # history key of the page in Chromium
        self.reloading = False
        self.loads = 0
        self.alt = {}               # https key -> http alternative for addresses typed without a scheme
        self.links = {}             # target_node -> URL, of the document shown

    # ----------------------------------------------------------- hooks
    def after_hello(self):
        from browsing.chromium import Browser
        self.browser = Browser(self.a.policy, self.vw, self.vh, lambda s: log(self.sid, s))
        log(self.sid, f"Chromium started in {self.browser.startup_ms} ms "
                      f"(viewport {self.vw}x{self.vh}, {self.browser.memory_kib() // 1024} MB resident)")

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

    def on_reload(self, msg):
        self.reloading = True
        super().on_reload(msg)

    def page(self, key):
        from browsing.convert import Converter, capture, message_page
        b = self.browser
        t0 = time.monotonic()
        if (b.page.viewport_size or {}) != {"width": self.vw, "height": self.vh}:
            b.resize(self.vw, self.vh)
        note = ""
        if key != self.loaded or self.reloading:
            self.reloading = False
            err = self.navigate(key)
            if err:
                self.loaded = None
                log(self.sid, f"load failed: {err}")
                return message_page(self.fonts_db(), self.face_info, f"error:{self.next_key()}", self.vw,
                                    "The page could not be loaded",
                                    [self.history[self.at][1], err])
            note = f"load {int((time.monotonic() - t0) * 1000)} ms"
            self.loaded = key
        else:
            b.page.wait_for_timeout(300)        # relayout after a resize
            note = "relayout"
        t1 = time.monotonic()
        cap, tm = capture(b.page, b.cdp)
        t2 = time.monotonic()
        conv = Converter(self.fonts_db(), self.face_info, self.fmt, self.palette)
        conv.prepare(cap)
        page, st = conv.to_page(cap, cap["url"])
        t3 = time.monotonic()
        self.history[self.at] = (key, cap["url"])
        self.links = page.links
        mem = b.memory_kib()
        log(self.sid, f"{cap['url']}: {note}, capture {int((t2 - t1) * 1000)} ms {tm}, "
                      f"convert {int((t3 - t2) * 1000)} ms; {len(page.objects)} objects "
                      f"({st['rects']} rects, {st['texts']} texts, {st['images']} images), "
                      f"{st['chars']} chars, {st['replaced_chars']} replaced, "
                      f"{st['fallback_glyphs']} fallback glyphs, {st['icon_runs']} icon-font runs omitted, "
                      f"{st['clipped_out']} clipped out, {st['frames_skipped']} frames not shown, "
                      f"{st['links']} links in {st['regions']} regions; "
                      f"page {page.w // 64}x{page.h // 64} px; Chromium {mem // 1024} MB, "
                      f"server {own_rss_kib() // 1024} MB resident")
        return page

    def close(self):
        if self.browser:
            alive = self.browser.close()
            log(self.sid, "Chromium closed" + (f"; processes still alive: {alive}" if alive else ""))
            self.browser = None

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

    def navigate(self, key):
        """Loads key (then its http alternative); None, or the reason it failed."""
        from playwright.sync_api import Error as PlaywrightError, TimeoutError as PlaywrightTimeout
        b = self.browser
        err = None
        for url in [key] + ([self.alt[key]] if key in self.alt else []):
            b.fresh_page()
            b.guard.take()
            try:
                r = b.page.goto(url, wait_until="load", timeout=self.a.load_timeout * 1000)
            except PlaywrightTimeout:
                if b.page.url in ("about:blank", ""):
                    err = f"no answer within {self.a.load_timeout} s"
                    continue
                log(self.sid, f"{url}: load event not reached in {self.a.load_timeout} s, showing what arrived")
                return None
            except PlaywrightError as e:
                err = self.explain(str(e).splitlines()[0], b.guard.take())
                continue
            if r is not None and r.headers.get("x-splitweb-refused") == "1":
                ev = [t for k, t in b.guard.take() if k == "refused"]
                err = ("the name could not be resolved" if ev and all("cannot resolve" in t for t in ev)
                       else "refused: the address is not a public internet destination")
                continue
            try:
                b.page.wait_for_load_state("networkidle", timeout=SETTLE_MAX_MS)
            except PlaywrightTimeout:
                pass
            return None
        return err

    @staticmethod
    def explain(msg, events):
        refused = [t for k, t in events if k == "refused"]
        if refused and ("TUNNEL" in msg or "PROXY" in msg):
            if all("cannot resolve" in t for t in refused):
                return "the name could not be resolved"
            return "refused: the address is not a public internet destination"
        for code, text in (("ERR_NAME_NOT_RESOLVED", "the name could not be resolved"),
                           ("ERR_CONNECTION_REFUSED", "the site refused the connection"),
                           ("ERR_TUNNEL_CONNECTION_FAILED", "the site could not be reached"),
                           ("ERR_CERT", "the site's certificate is not valid"),
                           ("ERR_TIMED_OUT", "the connection timed out"),
                           ("ERR_UNSAFE_PORT", "Chromium does not connect to this port"),
                           ("ERR_SSL", "no secure connection could be made"),
                           ("ERR_ABORTED", "the load was aborted (perhaps a download)")):
            if code in msg:
                return f"{text} ({msg.split('net::')[-1].split()[0]})"
        return msg[:200]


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
