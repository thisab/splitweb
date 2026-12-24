"""Splitweb browsing server (milestone 2, phase 1): real websites rendered by Chromium.

Usage (from the repository root, after the installation in docs/RUNNING.md):
  .venv/bin/python server/browse.py --plaintext [--host ADDRESS] [--port 8091]

Each client session gets its own sandboxed Chromium (Playwright's headless shell) with a
temporary profile and a viewport equal to the client's, behind its own network guard
(D-092). An address typed in the client is loaded, converted to a protocol document
(server/browsing/convert.py) and sent through the shared session (server/swcore).
RESIZE lays the same page out again at the new size without reloading it.

With INTERACTION (feature 13, protocol 0.5, D-194) clicks and entered text are replayed in
the page (browsing/interact.py), and a page that changes after its load is captured again
once (late recapture, PROTOCOL.md 10.13). No downloads; characters outside windows-1252
become "?"; CSS background images are not drawn. Before accepting connections the server checks its prerequisites (Liberation
fonts, Chromium starting with its sandbox, renderers sandboxed) and exits with a message
if one is missing.
"""
import argparse
import select
import sys
import threading
import time
from dataclasses import replace
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from swcore.session import (Closed, Session, add_common_args, log, norm, same_document, serve,  # noqa: E402
                            FEATURES, NO_CHANGE, REFRESHED, REFUSED)
from swcore.ref04 import P  # noqa: E402
from browsing.netguard import Policy  # noqa: E402

LOAD_TIMEOUT_MS = 30000
RECAP_DELAY_S = 2.0         # late recapture (10.13): the check starts this long after END_DOCUMENT,
RECAP_START_BY_S = 5.0      # at the latest this long after it,
RECAP_BEGIN_BY_S = 10.0     # and its document is begun by then, or nothing is sent
SETTLE_WINDOW_S = 15.0      # D-232: an automatic refresh is begun at most this long after the result (10.13.2)
SERVER_BUSY = 6             # the protocol's fatal error for a server that cannot serve (10.6)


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
    FEATURES = FEATURES | {P.F_INTERACTION}

    def __init__(self, sock, sid, args):
        super().__init__(sock, sid, args)
        self.worker = None
        self.gen = 0
        self.job = None             # {gen, index, new, t0} of the request in progress
        self.reloading = False
        self.loads = 0
        self.links = {}             # target_node -> URL, of the document shown
        self.shown_size = None      # (w, h) the document shown was laid out for
        self.recap = None           # the late recapture planned: origin, gen (None: not started), load
        self.watch = None           # D-232: the settle watch after an interaction: id, origin, gen, refreshes

    # ----------------------------------------------------------- hooks
    def after_hello(self):
        from browsing.worker import Worker
        # the encoding policy and image limits fixed at HELLO (D-137 U7): candidates are
        # encoded in the worker thread, into the worker's candidate store
        args = (self.fonts_db(), self.face_info, self.policy, self.limits, self.strategy)
        self.worker = Worker(self.sid, self.a, lambda: (self.vw, self.vh), args,
                             lambda: self.gen, lambda s: log(self.sid, s), interaction=self.interacting())
        self.worker.start()
        if not self.worker.ready.wait(120):
            raise Closed("Chromium startup timed out")
        if self.worker.start_error is not None:
            log(self.sid, f"Chromium did not start: {self.worker.start_error}")
            self.error(SERVER_BUSY, 1, 0, self.worker.public_error)

    def resolve(self, typed):
        """The entry key is the original address, the announced URL includes the scheme.
        Only open_entry may use a missing scheme to offer a fallback (D-217)."""
        t = typed.strip()
        if not t or any(c in t for c in " \t\r\n"):
            return None
        scheme, sep, rest = t.partition("://")
        if sep:
            if scheme.lower() not in ("http", "https") or not rest:
                return None
            return t, t
        return t, "https://" + t

    def no_page(self, typed):
        return f"cannot open {typed}: only http:// and https:// addresses"

    def link_target(self, region):
        """The full URL of the clicked link (the region's href is for display only)."""
        return self.links.get(region["target_node"])

    def go(self, typed):
        """A typed address or a link. The address of the document shown reloads it; a
        fragment of it is handled by the session core without a load (D-094, D-115)."""
        r = self.resolve(typed)
        if r and self.shown >= 0 and self.last_page is not None and "#" not in r[1] \
                and norm(r[1]) == norm(self.history[self.shown][1]):
            log(self.sid, f"{r[1]}: the address shown, reloaded")
            self.on_reload({})
            return
        super().go(typed)

    def open_entry(self, r):
        typed, url = r
        self.history[self.at] = (url, url)
        self.request(self.at, new=True, alt="http://" + typed if typed != url else None)

    def show(self):
        """BACK, FORWARD, RELOAD, RESIZE: (re)load the entry self.at on the worker."""
        idx = self.at
        if not self.reloading and idx != self.shown and self.last_page is not None and self.shown >= 0 \
                and same_document(norm(self.history[idx][1]), norm(self.history[self.shown][1])):
            self.shown = idx        # another fragment of the document shown
            self.show_fragment()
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

    def request(self, idx, new, alt=None):
        if self.job:
            self.abandon()
        self.gen += 1
        url = self.history[idx][1]
        referer = self.history[self.shown][1] if new and self.shown >= 0 else None
        self.job = {"gen": self.gen, "index": idx, "new": new, "t0": time.monotonic()}
        self.at = idx
        self.worker.submit({"gen": self.gen, "url": url, "alt": alt,
                            "reload": self.reloading, "referer": referer})

    def tick(self):
        super().tick()
        if self.worker is None:
            return
        if self.worker.browser_end:
            self.error(SERVER_BUSY, 1, 0, f"{self.worker.browser_end}. Text typed in a page and not sent is lost")
        for res in self.worker.take():
            if res.interaction is not None:
                if self.ia is not None and res.gen == self.ia.get("gen"):
                    self.end_interaction(res)
                continue
            if res.recapture:
                self.end_recapture(res)
                continue
            if res.settle is not None:
                self.end_settle(res)
                continue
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
                page = self.error_page(res, self.history[idx][1])
            else:
                page = res.page
                page.load = res.load
                self.history[idx] = (res.url, res.url)      # the effective URL
            same = not res.error and res.load is not None and res.load == self.shown_load
            self.at = self.shown = idx
            self.shown_size = res.size if not res.error else (self.vw, self.vh)
            self.links = getattr(page, "links", {})
            self.present(page, job["t0"], same_page=same)
            if res.error:
                self.last_page = None   # an error page has no fragments: a link to one loads
            elif not same:
                self.plan_recapture()
        self.recapture_tick()
        self.settle_tick()

    def error_page(self, res, url):
        from browsing.convert import message_page
        heading = {"timeout": "The page took too long to process",
                   "internal": "Internal error in the Splitweb server"}.get(res.kind, "The page could not be loaded")
        return message_page(self.fonts_db(), self.face_info, f"error:{self.next_key()}", self.vw, heading,
                            [url, res.error])

    # ----------------------------------------------------------- interaction (10.12)
    def busy(self):
        return self.job is not None

    def dispatch(self, ia):
        """Steps 4 to 6 on the worker: the job names the target element by its backend node
        and carries what the checks compare against (the latest document's page load, the
        region's kind and flags, the field's value key)."""
        m, r = ia["msg"], ia["region"]
        tn = m["target_node"]
        page = self.last_page
        info = (getattr(page, "targets", None) or {}).get(tn)
        if info is None:
            self.finish(REFUSED)
            return
        if len(info) > 2 and info[2] and not self.image_delivered(info[2]["image"]):
            # D-214: a target inside a frame; the user saw it only if the frame's image reached the
            # client (10.12 step 4 item 4.4.6)
            log(self.sid, f"interaction {ia['seq']}: refused: the frame's image did not reach the client")
            self.finish(REFUSED)
            return
        self.gen += 1
        ia["gen"] = self.gen
        job = {"task": "interact", "gen": self.gen, "seq": ia["seq"], "origin": ia["origin"],
               "deadline": ia["origin"] + 58.0, "load": self.shown_load, "shown": page, "bid": info[0],
               "kind": r["kind"], "url": "(interaction)"}
        if len(info) > 2 and info[2]:
            job["frame"] = info[2]
        if len(info) > 3 and info[3]:
            job["label"] = info[3]          # D-225: a label's region; its control is checked too
        if ia["op"] == P.CLICK:
            job.update(op="click", x=m["x"] / 64, y=m["y"] / 64, sx=m["scroll_x"] / 64, sy=m["scroll_y"] / 64,
                       layer=ia.get("layer"))
        else:
            fl = page.fields.get(tn) if getattr(page, "fields", None) else None
            job.update(op="text", text=m["text"].decode("cp1252").replace("\r\n", "\n"),
                       submit=bool(m["flags"] & P.INPUT_SUBMIT), vkey=fl[1] if fl else None,
                       multiline=bool(r["flags"] & P.RF_MULTILINE))
        self.worker.submit(job)

    def abandon_interaction(self):
        ia = self.ia
        if ia is not None and ia.get("gen") == self.gen:
            self.gen += 1
            self.worker.interrupt()

    def history_push(self, url):
        """A new history entry after the one shown, shown now (an interaction's navigation)."""
        del self.history[self.shown + 1:]
        self.history.append((url, url))
        self.at = self.shown = len(self.history) - 1

    def end_interaction(self, res):
        """The worker's answer: its document or SCROLL_TO FRAGMENT, then the result."""
        a, ia = res.interaction, self.ia
        if a.get("doc") == "new":
            self.history_push(res.url or self.history[self.shown][1])
            if res.error:
                page = self.error_page(res, self.history[self.shown][1])
            else:
                page = res.page
                page.load = res.load
            self.shown_size = res.size or (self.vw, self.vh)
            self.links = getattr(page, "links", {})
            self.present(page, ia["origin"])
            if res.error:
                self.last_page = None
            else:
                self.plan_recapture()
        elif a.get("doc") == "refresh":
            page = res.page
            page.load = res.load
            if a.get("push"):
                self.history_push(res.url)      # history.pushState: the page added an entry
            else:
                self.history[self.shown] = (res.url, res.url)
            self.shown_size = res.size
            self.links = getattr(page, "links", {})
            self.present(page, ia["origin"], same_page=True, restore=True)
        elif a.get("fragment"):
            self.history_push(a["fragment"])
            self.scroll_to_fragment()
        self.finish(a["outcome"], a.get("flags", 0))
        self.plan_settle(a)

    # ----------------------------------------------------------- late recapture (10.13)
    def plan_recapture(self):
        if self.interacting() and self.shown_load is not None and self.recap_delay() > 0:
            self.recap = {"origin": time.monotonic(), "gen": None, "load": self.shown_load}

    def recapture_tick(self):
        rc = self.recap
        if rc is None or rc["gen"] is not None:
            return
        age = time.monotonic() - rc["origin"]
        if age > RECAP_START_BY_S:
            log(self.sid, "late recapture: not started in time; none for this page")
            self.recap = None
        elif age >= self.recap_delay() and self.job is None and self.ia is None:
            self.gen += 1
            rc["gen"] = self.gen
            self.worker.submit({"task": "recapture", "gen": self.gen, "soft": True, "load": rc["load"],
                                "shown": self.last_page, "deadline": rc["origin"] + RECAP_BEGIN_BY_S,
                                "url": "(late recapture)"})

    def recap_delay(self):
        return min(RECAP_START_BY_S, max(0.0, getattr(self.a, "late_recapture", RECAP_DELAY_S)))

    def cancel_recapture(self):
        rc, self.recap = self.recap, None
        if rc is not None and rc["gen"] is not None and rc["gen"] == self.gen:
            self.gen += 1               # the worker stops at its next check (soft: no renderer ended)
            log(self.sid, "late recapture: cancelled by a request")
        w, self.watch = self.watch, None
        if w is not None:
            if w["gen"] is not None and w["gen"] == self.gen:
                self.gen += 1           # the same: the watch stops at its next reading
            log(self.sid, f"automatic refresh (D-232): cancelled by a request, "
                          f"{int((time.monotonic() - w['origin']) * 1000)} ms after the result")

    def end_recapture(self, res):
        rc = self.recap
        if rc is None or res.gen != rc["gen"]:
            return
        self.recap = None
        if res.page is None:
            return
        if time.monotonic() - rc["origin"] > RECAP_BEGIN_BY_S:
            log(self.sid, "late recapture: ready too late; nothing sent")
            return
        res.page.load = res.load
        self.history[self.shown] = (res.url, res.url)
        self.links = getattr(res.page, "links", {})
        self.present(res.page, rc["origin"], same_page=True, restore=True)

    # ----------------------------------------------------------- automatic refresh (10.13.2, D-232)
    def plan_settle(self, a):
        """After an interaction's result: the worker's settle watch, if it planned one (frames that
        were left without regions, or the click's frames). Its origin is now, the result sent."""
        st = a.get("settle")
        if not st or not self.interacting() or a.get("outcome") not in (REFRESHED, NO_CHANGE):
            return
        if self.job is not None or self.ia is not None or self.shown_load is None:
            log(self.sid, "automatic refresh (D-232): not started, a request is in progress")
            return
        self.watch = {"id": st["id"], "origin": time.monotonic(), "gen": None, "refreshes": 0,
                      "load": self.shown_load}

    def settle_tick(self):
        """Submits the watch's next turn when the worker is free (a soft job: anything the client
        asks cancels it first, PROTOCOL.md 10.13 Cancellation)."""
        w = self.watch
        if w is None or w["gen"] is not None:
            return
        if time.monotonic() - w["origin"] > SETTLE_WINDOW_S:
            log(self.sid, "automatic refresh (D-232): the window ended while the worker was busy")
            self.watch = None
        elif self.job is None and self.ia is None and self.recap is None:
            self.gen += 1
            w["gen"] = self.gen
            self.worker.submit({"task": "settle", "gen": self.gen, "soft": True, "id": w["id"], "load": w["load"],
                                "shown": self.last_page, "origin": w["origin"],
                                "deadline": w["origin"] + SETTLE_WINDOW_S, "url": "(settle watch)"})

    def end_settle(self, res):
        w = self.watch
        if w is None or res.gen != w["gen"]:
            return                      # cancelled: never shown
        st = res.settle
        if st["state"] == "paused":
            w["gen"] = None             # another request was handled first; the next turn when idle
            return
        if st["state"] != "refresh" or res.page is None:
            self.watch = None
            return
        late = time.monotonic() - w["origin"]
        if late > SETTLE_WINDOW_S or res.load != self.shown_load or res.size != (self.vw, self.vh):
            log(self.sid, f"automatic refresh (D-232): not sent ({'too late' if late > SETTLE_WINDOW_S else 'the page or the viewport changed'})")
            self.watch = None
            return
        res.page.load = res.load
        self.history[self.shown] = (res.url, res.url)
        self.shown_size = res.size
        self.links = getattr(res.page, "links", {})
        self.present(res.page, w["origin"], same_page=True, restore=True)
        w["refreshes"] += 1
        log(self.sid, f"automatic refresh (D-232): document {self.revision} sent {int(late * 1000)} ms after the "
                      f"result (refresh {w['refreshes']})")
        if st.get("last"):
            self.watch = None
        else:
            w["gen"] = None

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


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    add_common_args(ap)
    ap.add_argument("--load-timeout", type=int, default=LOAD_TIMEOUT_MS // 1000,
                    help="seconds to wait for a page's load event (default 30)")
    ap.add_argument("--page-deadline", type=int, default=60,
                    help="seconds a request may take from load to converted page (default 60)")
    ap.add_argument("--late-recapture", type=float, default=RECAP_DELAY_S, metavar="SECONDS",
                    help="with INTERACTION, check a newly loaded page again this long after its "
                         "document (at most 5) and send one refresh if it changed (PROTOCOL.md 10.13); "
                         "0 disables it (default 2)")
    ap.add_argument("--allow-test-origin", type=parse_origin, action="append", default=[],
                    metavar="ADDRESS:PORT",
                    help="testing only: also allow this exact non-public address and port "
                         "(local test pages); never needed to browse websites")
    ap.add_argument("--browser", choices=("shell", "headed", "headless"), default=None,
                    help="browser backend: shell (default) is the headless shell; headed: the full "
                         "Chromium build in a private X server per session (Xvfb); opt-in, D-204; headless: the "
                         "full build in its new headless mode, no X server, D-245")
    ap.add_argument("--browser-config", metavar="FILE",
                    help="TOML file that selects the operating system's own browser (D-235, "
                         "docs/RUNNING.md 5.10). Without it the pinned test build runs, which opens "
                         "only local test pages (--allow-test-origin)")
    ap.add_argument("--frames", choices=("off", "show"), default="off",
                    help="frame content (<iframe>, <frame>): off (default) is not shown; show: each "
                         "visible frame box is sent as a bitmap of Chromium's pixels, after the page's "
                         "other images and within a per-page cap (D-212); never clickable")
    ap.set_defaults(max_sessions=None)
    a = ap.parse_args()
    a.policy = Policy(a.allow_test_origin)
    from browsing import browserconf, discover, sysbrowser, updates
    if sysbrowser.privileged():
        sys.exit("splitweb browse: this server does not run as root or with capabilities, and never needs them: start it as an ordinary user")
    from browsing.chromium import preflight
    from browsing.fonts import Fonts
    missing = Fonts().missing()
    if missing:
        sys.exit(f"splitweb browse: the Liberation fonts are not installed ({', '.join(missing)}). "
                 f"See docs/RUNNING.md, \"Browsing server\".")
    try:
        conf = browserconf.load(a.browser_config) if a.browser_config else browserconf.BrowserConfig()
        conf = replace(conf, backend=a.browser or conf.backend)
        a.browser = conf.backend
        if a.max_sessions is None:      # D-241: personal mode serves one client at a time unless told otherwise
            a.max_sessions = 1 if conf.source == "system" and conf.mode == "personal" else 4
        if conf.source == "system":
            sysbrowser.clean_environment()
        a.system = sysbrowser.SystemBrowser(conf, lambda s: print(f"splitweb browse: {s}", flush=True)) \
            if conf.source == "system" else None
    except browserconf.ConfigError as e:
        sys.exit(f"splitweb browse: the browser configuration {e}")
    except sysbrowser.BrowserRefused as e:
        sys.exit(f"splitweb browse: the system browser is refused: {e}")
    old = updates.release_note()
    if old:
        print(f"splitweb browse: WARNING: {old}", flush=True)
    ok, msg = preflight(backend=a.browser, system=a.system)
    if not ok:
        if a.system is not None and a.system.inst is not None:
            advice = discover.advice(a.system.inst.exe.path)
            print("\n" + advice if advice else "", file=sys.stderr, flush=True)
        sys.exit(f"splitweb browse: {msg}")
    print(f"splitweb browse: {msg}", flush=True)
    print(f"splitweb browse: browser backend {a.browser}, frames {a.frames}", flush=True)
    if a.system is None:
        print("splitweb browse: PINNED TEST BROWSER: only local test pages can be opened (--allow-test-origin); "
              "browsing needs the system browser (--browser-config, docs/RUNNING.md 5.10)", flush=True)
    from browsing.xserver import abandoned, orphans
    for name, removed, why in abandoned():
        if removed:
            print(f"splitweb browse: removed an abandoned private X directory ({name}): {why}", flush=True)
        else:
            print(f"splitweb browse: private X directory {name} not removed (uncertain ownership "
                  f"or in use): {why}", flush=True)
    for name, removed, why in sysbrowser.abandoned_homes():
        print(f"splitweb browse: private browser home {name} {'removed' if removed else 'not removed'}: {why}",
              flush=True)
    for pid, _ in orphans():        # reported, never ended by the server (D-204)
        print(f"splitweb browse: WARNING: X server sandbox not owned by this server "
              f"(an earlier run or another server): pid {pid}", flush=True)
    if a.allow_test_origin:
        print("splitweb browse: TEST ORIGINS ALLOWED: "
              + ", ".join(f"{h}:{p}" for h, p in a.allow_test_origin), flush=True)
    if a.system is not None:
        threading.Thread(target=watch_updates, args=(a.system,), daemon=True).start()
    serve(a, BrowseSession, "splitweb browsing server")


def watch_updates(system, every=3600.0):
    """An idle server learns of browser updates too: the time allowed runs from when they are seen."""
    from browsing import updates
    said = updates.release_note()
    while True:
        time.sleep(every)
        note = updates.release_note()
        if note != said:                # a server that runs for months says it too
            said = note
            print(f"splitweb browse: WARNING: {note}", flush=True)
        try:
            system.look()
        except Exception as e:
            print(f"splitweb browse: the look for browser updates failed: {type(e).__name__}: {e}", flush=True)


if __name__ == "__main__":
    main()
