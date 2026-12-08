"""The Chromium side of one browsing session, on its own thread (D-094).

Playwright's synchronous API belongs to the thread that started it, so this thread owns
the session's Playwright and browser and does all their work: loading, capturing and
converting pages. The session thread stays free to read the client, answer pings and
send documents. It sends requests with submit(); each carries a generation number, and
the worker gives up on a request as soon as the session's current generation differs
(interrupt() also cuts the browser's network connections). Results are handed back
through a queue, with a byte on a pipe to wake the session's select().
"""
import os
import queue
import threading
import time
from urllib.parse import urldefrag

SETTLE_MAX_MS = 3000
RELAYOUT_MS = 300           # at most, after a viewport change (settle())
STABLE_POLL_MS = 50
MAX_RELAYOUTS = 3           # viewport changes followed within one request


def same_document(a, b):
    return bool(a and b) and urldefrag(a)[0] == urldefrag(b)[0]


class Result:
    def __init__(self, gen, page=None, url=None, error=None, size=None):
        self.gen, self.page, self.url, self.error = gen, page, url, error
        self.size = size            # (w, h) of the viewport the page was laid out for


SIGNATURE_JS = """() => [document.documentElement.scrollWidth, document.documentElement.scrollHeight,
  document.body ? document.body.getElementsByTagName('*').length : 0]"""
TWO_FRAMES_JS = "() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(() => r(0))))"


def settle(page, max_ms=RELAYOUT_MS):
    """After a viewport change: two animation frames (the new layout is painted), then
    until the page's size and element count stop changing for one poll, at most max_ms.
    Pages that lay themselves out again from a resize handler with a delay longer than
    this are captured before that."""
    t0 = time.monotonic()
    page.evaluate(TWO_FRAMES_JS)
    sig = page.evaluate(SIGNATURE_JS)
    while (time.monotonic() - t0) * 1000 + STABLE_POLL_MS <= max_ms:
        page.wait_for_timeout(STABLE_POLL_MS)
        now = page.evaluate(SIGNATURE_JS)
        if now == sig:
            break
        sig = now


class Worker(threading.Thread):
    def __init__(self, sid, args, viewport, convert_args, current_gen, log):
        super().__init__(daemon=True, name=f"chromium-{sid}")
        self.sid, self.a, self.viewport = sid, args, viewport       # viewport(): (w, h), latest
        self.convert_args, self.current_gen, self.log = convert_args, current_gen, log
        self.jobs, self.results = queue.Queue(), queue.Queue()
        self.wake_r, self.wake_w = os.pipe()
        os.set_blocking(self.wake_r, False)
        os.set_blocking(self.wake_w, False)
        self.ready = threading.Event()
        self.browser, self.start_error, self.alive_after_close = None, None, []
        self.tab_url = None         # URL of the document loaded in the tab, None after a failure

    # ------------------------------------------------ session thread
    def submit(self, job):
        self.jobs.put(job)

    def interrupt(self):
        b = self.browser
        if b is not None:
            b.guard.abort()

    def stop(self, timeout=30):
        self.interrupt()
        self.jobs.put(None)
        self.join(timeout)
        for fd in (self.wake_r, self.wake_w):
            try:
                os.close(fd)
            except OSError:
                pass
        return self.alive_after_close

    def take(self):
        """Results that arrived; drains the wake-up pipe."""
        try:
            os.read(self.wake_r, 4096)
        except (BlockingIOError, OSError):
            pass
        out = []
        while True:
            try:
                out.append(self.results.get_nowait())
            except queue.Empty:
                return out

    # ------------------------------------------------ worker thread
    def post(self, result):
        self.results.put(result)
        try:
            os.write(self.wake_w, b"x")
        except OSError:
            pass

    def run(self):
        from .chromium import Browser
        try:
            w, h = self.viewport()
            self.browser = Browser(self.a.policy, w, h, self.log)
        except Exception as e:
            self.start_error = str(e).splitlines()[0] if str(e) else type(e).__name__
            self.ready.set()
            return
        self.ready.set()
        try:
            while True:
                job = self.jobs.get()
                if job is None:
                    break
                try:
                    self.handle(job)
                except Exception as e:
                    self.tab_url = None
                    self.log(f"error while loading {job['url']}: {type(e).__name__}: {str(e).splitlines()[0] if str(e) else ''}")
                    self.post(Result(job["gen"], error=f"internal error ({type(e).__name__})"))
        finally:
            self.alive_after_close = self.browser.close()

    def stale(self, job):
        return job["gen"] != self.current_gen()

    def handle(self, job):
        """job: gen, url, alt (http alternative or None), reload, referer."""
        from .convert import Converter, capture
        if self.stale(job):
            return
        b = self.browser
        b.guard.resume()
        t0 = time.monotonic()
        if not job["reload"] and same_document(self.tab_url, job["url"]) \
                and urldefrag(self.tab_url)[1] == urldefrag(job["url"])[1]:
            note = "relayout"
            size = self.fit_viewport()
        else:
            self.tab_url = None
            err = self.navigate(job)
            if self.stale(job):
                return
            if err:
                self.log(f"load failed: {err}")
                self.post(Result(job["gen"], error=err))
                return
            self.tab_url = b.page.url
            note = f"load {int((time.monotonic() - t0) * 1000)} ms"
            size = self.fit_viewport()
        # A RESIZE that arrives during the capture or conversion is followed here: the
        # work is done again at the newest size (at most MAX_RELAYOUTS times; the
        # session checks the size of the result once more, D-097).
        for attempt in range(MAX_RELAYOUTS):
            if attempt:
                note += f", laid out again for {self.viewport()[0]}x{self.viewport()[1]}"
                size = self.fit_viewport()
            if self.stale(job):
                return
            t1 = time.monotonic()
            cap, tm = capture(b.page, b.cdp)
            if self.stale(job):
                return
            t2 = time.monotonic()
            fonts, face_info, fmt, palette, image_cache = self.convert_args
            conv = Converter(fonts, face_info, fmt, palette, image_budget=image_cache)
            conv.prepare(cap, page=b.page, cdp=b.cdp)
            page, st = conv.to_page(cap, cap["url"])
            t3 = time.monotonic()
            if self.stale(job) or tuple(self.viewport()) == size:
                break
        if self.stale(job):
            return
        mem = b.memory_kib()
        self.log(f"{cap['url']}: {note}, capture {int((t2 - t1) * 1000)} ms {tm}, "
                 f"convert {int((t3 - t2) * 1000)} ms; {cap.get('revealed', 0)} content-visibility:auto "
                 f"revealed; {len(page.objects)} objects "
                 f"({st['rects']} rects, {st['texts']} texts, {st['images']} images), "
                 f"{st['chars']} chars, {st['replaced_chars']} replaced, "
                 f"{st['fallback_glyphs']} fallback glyphs, {st['icon_runs']} icon-font runs omitted, "
                 f"{st['clipped_out']} clipped out, {st['frames_skipped']} frames not shown, "
                 f"{st['bitmaps']} bitmaps {st['bitmap_kinds']} ({st['bitmap_reused']} reused, "
                 f"{st['bitmap_over_budget']} over budget, {st['bitmap_bytes']} bytes; "
                 f"{st.get('captures', 0)} captures of {st.get('captured_px', 0)} px in {st.get('capture_ms', 0)} ms), "
                 f"{st['links']} links in {st['regions']} regions ({st['regions_covered']} covered), "
                 f"{st.get('anchors', 0)} fragment targets; "
                 f"{st['unknown_colors']} unknown colours, {st['transparent_text']} transparent text runs, "
                 f"{st['effect_text']} as bitmaps, {st['stroke_text']} stroked; "
                 f"page {page.w // 64}x{page.h // 64} px; Chromium {mem // 1024} MB, "
                 f"server {own_rss_kib() // 1024} MB resident")
        self.post(Result(job["gen"], page=page, url=cap["url"], size=size))

    def fit_viewport(self):
        """Sets the tab to the latest client viewport (a RESIZE may arrive during a load)
        and lets the page lay itself out again; returns that (w, h)."""
        b = self.browser
        w, h = self.viewport()
        if (b.page.viewport_size or {}) != {"width": w, "height": h}:
            b.resize(w, h)
            settle(b.page)
        return (w, h)

    def navigate(self, job):
        """Loads the job's URL (then its http alternative); None, or the reason it failed."""
        from playwright.sync_api import Error as PlaywrightError, TimeoutError as PlaywrightTimeout
        b = self.browser
        err = None
        for url in [job["url"]] + ([job["alt"]] if job.get("alt") else []):
            if self.stale(job):
                return "stopped"
            b.fresh_page()
            b.guard.take()
            try:
                r = b.page.goto(url, wait_until="load", timeout=self.a.load_timeout * 1000,
                                referer=job.get("referer") or None)
            except PlaywrightTimeout:
                if b.page.url in ("about:blank", ""):
                    err = f"no answer within {self.a.load_timeout} s"
                    continue
                self.log(f"{url}: load event not reached in {self.a.load_timeout} s, showing what arrived")
                return None
            except PlaywrightError as e:
                err = explain(str(e).splitlines()[0], b.guard.take())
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


def own_rss_kib():
    with open("/proc/self/status") as f:
        for line in f:
            if line.startswith("VmRSS:"):
                return int(line.split()[1])
    return 0
