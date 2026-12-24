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
import signal
import threading
import time
from contextlib import contextmanager
from urllib.parse import urldefrag, urlsplit
from .world import World

SETTLE_MAX_MS = 3000
RELAYOUT_MS = 300           # at most, after a viewport change (settle())
STABLE_POLL_MS = 50
MAX_RELAYOUTS = 3           # viewport changes followed within one request
MAX_RECAPTURES = 1          # captures taken again because the page moved during one
# D-228, D-229: a frame that changed while its pixels were taken loses its regions (D-214); after
# an interaction the changed frames' digests are read every FRAME_SAMPLE_S until each has held
# still for FRAME_QUIET_SAMPLES readings, then the page is captured again: at most
# FRAME_RECOVERY_ATTEMPTS captures per request, all within FRAME_RECOVERY_BUDGET_S counted from
# the end of the first capture (readings, waits, captures and conversions included)
FRAME_RECOVERY_ATTEMPTS = 2
FRAME_RECOVERY_BUDGET_S = 2.5
FRAME_SAMPLE_S = 0.1
FRAME_QUIET_SAMPLES = 2
# D-251: while a frame holds still, another reading starts only if it can take this long (or twice
# the longer of the last two readings, if more) and still leave the time of the capture
FRAME_READ_RESERVE_S = 0.1
# D-232: the automatic refresh after an interaction (PROTOCOL.md 10.13.2): the frames that were
# left without regions, or the click's own frames, are watched while the worker is idle
SETTLE_WINDOW_S = 15.0      # from the INTERACTION_RESULT to the refresh's BEGIN_DOCUMENT
SETTLE_ARMING_S = 3.0       # the click's own frames, read unchanged, are watched this long for a change
SETTLE_QUIET_S = 0.3        # a frame read unchanged this long holds still
SETTLE_SAMPLE_S = 0.1       # readings this often ...
SETTLE_SLOW_SAMPLE_S = 0.25     # ... and this often after SETTLE_SLOW_AFTER_S
SETTLE_SLOW_AFTER_S = 3.0
SETTLE_CONTINUOUS_S = 3.0   # a frame changing this long without holding still does not hold the others back
SETTLE_FRAMES_MAX = 4       # frames watched per interaction
SETTLE_REFRESHES_MAX = 2    # refreshes per interaction
SETTLE_CAPTURES_MAX = 4     # captures per interaction (refreshes, and captures that sent nothing)
SETTLE_PER_LOAD = 3         # watches per page load that end with frames still changing (D-233)
SETTLE_MARGIN_S = 0.3       # a capture must end this long before the window does
PAGE_DEADLINE_S = 60        # one request, load to converted page (--page-deadline)
CANCEL_GRACE_S = 2.0        # an abandoned request still blocked in Chromium after this ...
KILL_GRACE_S = 5.0          # ... or one this long past its deadline: its renderers are ended
WATCH_S = 0.25



def frames_note(st):
    """The frame report of one capture (D-212; log only): frame elements and their states, frame
    documents in the snapshot, the frame bitmaps' outcomes, and the first elements: tag, host,
    box, state, in the snapshot, in the first viewport, loading=lazy. Host names only."""
    f = st["frames"]
    listed = "; ".join(f"{t} {h} {b[2]}x{b[3]}@{b[0]},{b[1]} {s} snap={i} view={v} lazy={z}" if b else
                       f"{t} {h} no box {s} snap={i} lazy={z}" for t, h, b, s, i, v, z in f["listed"])
    more = f["elements"] - len(f["listed"])
    return (f"frames ({f['mode']}): {f['elements']} elements {f['states']}, "
            f"{st['frame_documents']} frame documents in the snapshot, {f['outside_snapshot']} frames outside it "
            f"(another process, or not loaded), bitmaps {st.get('frame_bitmaps') or {}}"
            f"{', over the frame cap ' + str(st['frames_over_cap']) if st.get('frames_over_cap') else ''}"
            f"{': ' + listed if listed else ''}{f' (+{more} more)' if more > 0 else ''}"
            f"{'; regions inside frames ' + str(st['frame_regions']) if st.get('frame_regions') else ''}")

class Abandoned(Exception):
    """The request is no longer the session's current one (STOP, a newer request)."""


class Overdue(Exception):
    """The request passed its deadline."""


def same_document(a, b):
    return bool(a and b) and urldefrag(a)[0] == urldefrag(b)[0]


class Result:
    """kind: "page" (a converted page), or for an error: "network" (the site could not be
    reached or was refused), "timeout" (the request passed its deadline) or "internal"
    (a failure inside the server). load: the page load the page shows (interact.load_key).
    interaction: for an interaction job, its answer (interact.Interaction.answer); recapture:
    True for a late recapture (10.13), whose page is None when nothing is to be sent; settle:
    for a settle watch (D-232), {"state": "paused", "refresh" or "done", ...}."""
    def __init__(self, gen, page=None, url=None, error=None, size=None, kind=None, load=None,
                 interaction=None, recapture=False, settle=None):
        self.gen, self.page, self.url, self.error = gen, page, url, error
        self.size = size            # (w, h) of the viewport the page was laid out for
        self.kind = kind or ("page" if error is None else "network")
        self.load, self.interaction, self.recapture = load, interaction, recapture
        self.settle = settle


SIGNATURE_JS = """() => [document.documentElement.scrollWidth, document.documentElement.scrollHeight,
  document.body ? document.body.getElementsByTagName('*').length : 0]"""
TWO_FRAMES_JS = "() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(() => r(0))))"


def settle(page, max_ms=RELAYOUT_MS, world=None):
    """After a viewport change: two animation frames (the new layout is painted), then
    until the page's size and element count stop changing for one poll, at most max_ms.
    Pages that lay themselves out again from a resize handler with a delay longer than
    this are captured before that. The scripts run in the capture's world when given
    (world.World), else in the page's (tools)."""
    run = world.run if world is not None else page.evaluate
    t0 = time.monotonic()
    run(TWO_FRAMES_JS)
    sig = run(SIGNATURE_JS)
    while (time.monotonic() - t0) * 1000 + STABLE_POLL_MS <= max_ms:
        page.wait_for_timeout(STABLE_POLL_MS)
        now = run(SIGNATURE_JS)
        if now == sig:
            break
        sig = now


class Worker(threading.Thread):
    def __init__(self, sid, args, viewport, convert_args, current_gen, log, interaction=False):
        super().__init__(daemon=True, name=f"chromium-{sid}")
        from .convert import Targets
        self.interaction = interaction      # the session enabled INTERACTION (feature 13)
        self.targets = Targets()            # target_node values of the session (9.5)
        from .frames import FrameSessions
        self.frame_sessions = FrameSessions()   # sessions of frames in other processes (D-214)
        self.sid, self.a, self.viewport = sid, args, viewport       # viewport(): (w, h), latest
        self.convert_args, self.current_gen, self.log = convert_args, current_gen, log
        self.jobs, self.results = queue.Queue(), queue.Queue()
        self.wake_r, self.wake_w = os.pipe()
        os.set_blocking(self.wake_r, False)
        os.set_blocking(self.wake_w, False)
        self.ready = threading.Event()
        self.browser, self.start_error, self.alive_after_close = None, None, []
        self.public_error = "The browser on the server could not be started. The server's log says why"
        self.tab_url = None         # URL of the document loaded in the tab, None after a failure
        self.cur = None             # the request being handled: job, stage, deadline (watchdog)
        self.nav = None             # the main document's HTTP answer: status, chain (P4)
        self.closing = threading.Event()
        self.browser_pid = None
        self.store = None           # the session's candidate store (D-137 U7): this thread only
        self.noregion_pending = None    # D-227: (page load, static part) of the last capture, for the live part
        self.noregion_runs = {"key": None, "n": 0, "seen": set()}
        # D-228: frames of the page load shown that kept changing through a recovery (no recovery
        # for them again until any capture reads them unchanged, D-231), and the session's counters
        self.frames_unstable = {"key": None, "ids": set()}
        self.frames_unsure = set()      # D-251: of these the last recovery could not tell
        self.frame_recovery_stats = {"attempts": 0, "recovered": 0, "exhausted": 0, "skipped": 0, "ms": 0,
                                     "samples": 0}
        # D-232: the settle watch planned by the last interaction (this thread only), the frames of
        # the page load whose watch ended while they still changed (none again until a capture
        # reads them unchanged, as D-231), the watches of the page load, and the session's counters
        self.settle_watching = None
        self.watch_ids = 0
        self.watch_unstable = {"key": None, "ids": set()}
        self.watch_loads = {"key": None, "n": 0}
        self.watch_stats = {"watches": 0, "refreshes": 0, "unchanged": 0, "cancelled": 0, "expired": 0,
                            "readings": 0, "captures": 0, "read_ms": 0, "capture_ms": 0, "cpu_ms": 0}
        self.last_fscan = None      # the frames of the last capture_for (frames.FrameScan), its job's gen,
        self.last_cap_gen = None    # and how long it took (capture and conversion, seconds)
        self.last_cost = None

    # ------------------------------------------------ session thread
    def submit(self, job):
        self.jobs.put(job)

    def interrupt(self):
        b = self.browser
        if b is not None:
            b.guard.abort()

    def stop(self, timeout=30):
        self.interrupt()
        self.closing.set()
        self.jobs.put(None)
        self.join(timeout)
        b = self.browser
        if self.is_alive() and b is not None:       # it waits for a browser that does not answer: without one it goes on
            b.kill()
            self.join(15)
        if self.is_alive():         # its descriptors stay open: a late wake-up must not reach somebody else's
            return [b.bpid] if b is not None and b.bpid else ["the browser's thread"]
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
        self.wake()

    def run(self):
        from .chromium import Browser
        from .sysbrowser import Told
        from .watch import WatchError
        try:
            w, h = self.viewport()
            system = getattr(self.a, "system", None)        # the SystemBrowser (D-235), or None: pinned
            b = self.browser = Browser(self.a.policy, w, h, self.log, backend=getattr(self.a, "browser", None),
                                       system=system.current() if system else None)
            self.browser_pid = b.bpid
            b.watcher.ended = self.wake
            if b.watcher.reason:            # it came before the line above
                self.wake()
            # memory_kib queries SystemInfo over the worker's Playwright session.
            self.log(f"Chromium started in {b.startup_ms} ms "
                     f"(viewport {w}x{h}, {b.memory_kib() // 1024} MB resident)" + (f"; {b.landlock}" if system else ""))
        except Exception as e:
            if isinstance(e, Told):
                self.public_error = str(e)
            elif isinstance(e.__cause__, WatchError):
                self.public_error = e.__cause__.public
            self.start_error = str(e).splitlines()[0] if str(e) else type(e).__name__
            if self.browser is not None:
                self.alive_after_close = self.browser.close()
            self.closing.set()
            self.ready.set()
            return
        threading.Thread(target=self.watch, daemon=True, name=f"watchdog-{self.sid}").start()
        self.ready.set()
        try:
            while True:
                job = self.jobs.get()
                if job is None:
                    break
                deadline = job.get("deadline") or time.monotonic() + getattr(self.a, "page_deadline",
                                                                             PAGE_DEADLINE_S)
                self.cur = {"job": job, "stage": None, "deadline": deadline, "ended": None}
                self.noregion_pending = None
                if self.settle_watching is not None and job.get("task") != "settle":
                    # the session submits another request only after cancelling the watch (D-232)
                    self.settle_end(self.settle_watching, "cancelled by a request", "cancelled")
                try:
                    if job.get("task") == "interact":
                        self.interact(job)
                    elif job.get("task") == "recapture":
                        self.recapture(job)
                    elif job.get("task") == "settle":
                        self.settle_watch(job)
                    else:
                        self.handle(job)
                    self.noregion_after(job)
                except Exception as e:
                    self.tab_url = None
                    ended = self.cur["ended"]
                    what = f"{type(e).__name__}: {str(e).splitlines()[0] if str(e) else ''}"
                    if isinstance(e, Abandoned) or ended == "abandoned" or self.stale(job):
                        self.log(f"{job['url']}: abandoned ({what})" if ended else f"{job['url']}: abandoned")
                    elif isinstance(e, Overdue) or ended == "deadline":
                        self.log(f"{job['url']}: deadline passed ({what})")
                        self.post(Result(job["gen"], kind="timeout",
                                         error=f"the page took longer than {getattr(self.a, 'page_deadline', PAGE_DEADLINE_S)} s to process"))
                    else:
                        self.log(f"error while loading {job['url']} (internal): {what}")
                        self.post(Result(job["gen"], kind="internal", error=f"internal error ({type(e).__name__})"))
                finally:
                    self.cur = None
        finally:
            self.closing.set()
            self.alive_after_close = self.browser.close()

    @property
    def browser_end(self):
        """What the client is told when the watch ended the browser (D-260), or None. Known before its processes end, so before a call of this
        worker fails because of it: the session tells the client the reason, not the consequence."""
        b = self.browser
        return b.watcher.public if b is not None else None

    def wake(self):
        try:
            os.write(self.wake_w, b"x")
        except OSError:
            pass

    def frame_recovery(self, job, st, key, cost, fscan=None):
        """D-228, D-229: True to capture the page again because a frame with regions changed while
        its pixels were taken (its regions were left out, D-214). Only after an interaction's
        dispatch (nothing is dispatched again: the frames are read and the capture is taken again,
        nothing else); one recovery per request (the state is the request's, so a second capture
        of the same request, as D-207's, does not start another). Before each capture the changed
        frames are watched until they hold still (frame_settle); at most FRAME_RECOVERY_ATTEMPTS
        captures, all within FRAME_RECOVERY_BUDGET_S and before the request's deadline less the
        capture reserve; not for frames that kept changing through an earlier recovery of the same
        page load, until a capture of any kind reads them unchanged (D-231: every capture of the
        page with frames shown comes here first). When the frames do not settle, the last capture is used as it is: their regions
        left out. cost: the last capture and conversion, in seconds (an attempt needs as long
        again); fscan: the last capture's frames (frames.FrameScan), whose documents are read."""
        uns, fst = self.frames_unstable, self.frame_recovery_stats
        if uns["key"] != key:
            uns.update(key=key, ids=set())
            self.frames_unsure = set()
        stable = st.get("frames_stable") or set()
        self.frames_unsure -= stable
        # D-231: any capture of the page load that reads a frame unchanged (an interaction's, a
        # relayout's, a refresh's or a late recapture's) makes it recoverable again
        cleared = uns["ids"] & stable
        if cleared:
            uns["ids"] -= cleared
            if job.get("task") != "interact":
                self.log(f"frame recovery (D-231): {len(cleared)} frames that kept changing were read unchanged; "
                         f"a later interaction may recover them again")
        wu = self.watch_unstable
        if wu["key"] != key:
            wu.update(key=key, ids=set())
        wu["ids"] -= stable                                 # D-232: may be watched again
        cur = self.cur
        if cur is None or job.get("task") != "interact" or "frames_changed" not in st:
            return False
        changed = {f for f, has_regions in st["frames_changed"].items() if has_regions}
        rec = cur.get("frame_recovery")
        now = time.monotonic()

        def finish(outcome, why=""):
            ms = int((time.monotonic() - rec["t0"]) * 1000)
            fst[outcome] += 1
            fst["ms"] += ms
            rec["state"] = "done"
            self.log(f"frame recovery (D-229): {why}, {rec['attempts']} more captures, {rec['samples']} readings, "
                     f"+{ms} ms (session: {fst['attempts']} captures, {fst['recovered']} recovered, "
                     f"{fst['exhausted']} exhausted, {fst['skipped']} skipped, {fst['samples']} readings, "
                     f"+{fst['ms']} ms)")
            return False
        if rec is None:
            known = changed & uns["ids"]
            if known:
                fst["skipped"] += 1
                self.log(f"frame recovery (D-229): {len(known)} frames that kept changing earlier in this page "
                         f"load changed again; their regions are left out, no recovery")
            want = changed - uns["ids"]
            if not want:
                return False
            rec = cur["frame_recovery"] = {"state": "trying", "t0": now, "load": key, "attempts": 0, "ids": set(),
                                           "samples": 0, "final": None, "moved": set()}
        elif rec["state"] != "trying":
            return False
        want = changed - uns["ids"]
        rec["ids"] |= want
        if rec["load"] != key:
            return finish("exhausted", "not completed: another page load")
        if not want:
            gone = len(rec["ids"] - stable)
            return finish("recovered", "the frames were read unchanged" if not gone else
                          f"{gone} frames gone, the others read unchanged")
        why, still, late, unknown = None, None, set(), set()
        if rec["attempts"] >= FRAME_RECOVERY_ATTEMPTS:
            why = "attempts"
        elif self.stale(job) or cur.get("ended"):
            why = "request abandoned"
        elif rec["final"]:
            why = rec["final"]                  # the last capture the budget allowed
        else:
            why, still, limit = self.frame_settle(job, fscan, want, rec, cost)
            if why in ("time budget", "deadline") and still:
                if time.monotonic() + cost <= limit:
                    # some of the frames hold still, the others do not: one last capture for those
                    rec["final"], why = why, None
                else:
                    late = still                # a reading took longer than its reserve (D-251)
        if why:
            if not rec["attempts"]:
                unknown = want - rec["moved"] - late    # changed during one capture, not seen to change since
            if why == "request abandoned":      # decides nothing, whatever was seen until then (D-251)
                return finish("exhausted", f"not completed ({why})")
            # D-251: late and unknown frames may be recovered by the next request, but only once in a row
            # each, whatever other frames do meanwhile
            known = want - ((late | unknown) - self.frames_unsure)
            late, unknown = late - known, unknown - known
            self.frames_unsure = (self.frames_unsure | late | unknown) - known
            uns["ids"] |= known
            others = len(rec["ids"] & stable)
            return finish("exhausted", f"{len(known)} frames still changing, regions left out ({why})"
                          + (f", {others} others read unchanged" if others else "")
                          + (f", {len(late)} held still too late for a capture" if late else "")
                          + (f", {len(unknown)} not read long enough to tell" if unknown else ""))
        rec["attempts"] += 1
        fst["attempts"] += 1
        held = "held still" if still == want else f"{len(still)} of them held still"
        self.log(f"frame recovery (D-229): {len(want)} frames changed while their pixels were taken; {held} after "
                 f"{int((time.monotonic() - now) * 1000)} ms, capturing again (attempt {rec['attempts']} of "
                 f"{FRAME_RECOVERY_ATTEMPTS})")
        self.check(job)
        return True

    def frame_settle(self, job, fscan, want, rec, cost):
        """D-229: reads the digests of the frames in want (their visible state, as D-214 reads it)
        every FRAME_SAMPLE_S until each has been read unchanged FRAME_QUIET_SAMPLES times in a row
        (a frame that can no longer be read counts as still: the capture finds it gone). Only those
        frames are read; nothing in the page is changed. Stops while a capture (cost) still fits
        before the recovery's end: FRAME_RECOVERY_BUDGET_S from its start, or the request's deadline
        less the capture reserve, whichever is first. D-251: once a frame holds still there is a
        capture to lose, so whether another reading is taken is decided before it, with a reserve
        for its length: the capture is lost only to a reading longer than the reserve. While none
        does, there is nothing to lose and no reserve. rec["moved"] gets the frames read with a
        change between two readings. Returns (None or why it stopped: "time
        budget", "deadline" or "request abandoned"; the frames holding still; that end)."""
        from .convert import CAPTURE_RESERVE_S
        cur, fst = self.cur, self.frame_recovery_stats
        docs = {fd.frame_id: fd for fd in (fscan.docs if fscan is not None else ()) if fd.frame_id in want}
        budget_end = rec["t0"] + FRAME_RECOVERY_BUDGET_S
        deadline_end = cur["deadline"] - CAPTURE_RESERVE_S
        limit = min(budget_end, deadline_end)
        over = "deadline" if deadline_end <= budget_end else "time budget"
        prev, quiet, took = {}, dict.fromkeys(want, 0), 0.0
        while True:
            if self.stale(job) or cur.get("ended"):
                return "request abandoned", set(), limit
            t_s = time.monotonic()
            got = self.frame_digests([docs[f] for f in want if f in docs])
            rec["samples"] += 1
            fst["samples"] += 1
            for f in want:
                d = got.get(f)
                if d is None:
                    quiet[f] = FRAME_QUIET_SAMPLES
                elif f in prev and prev[f] == d:
                    quiet[f] += 1
                else:
                    quiet[f] = 0
                    if f in prev:
                        rec["moved"].add(f)
                prev[f] = d
            still = {f for f in want if quiet[f] >= FRAME_QUIET_SAMPLES}
            now = time.monotonic()
            if still == want:
                return (None if now + cost <= limit else over), still, limit
            before, took = took, now - t_s
            reserve = max(FRAME_READ_RESERVE_S, 2 * max(before, took)) if still else 0.0
            wait = max(0.0, FRAME_SAMPLE_S - (now - t_s))
            if now + wait + reserve + cost > limit:
                return over, still, limit
            time.sleep(wait)

    def frame_digests(self, docs):
        """{frame id: digest} of the frame documents read now; None for one that cannot be read
        (gone, navigated, its process ended)."""
        from .frames import read_digest
        return {fd.frame_id: read_digest(fd) for fd in docs}

    def noregion_after(self, job):
        """D-227 (log only): the live part of the no-region diagnostic, after the answer was posted,
        for the pictures of the last capture; at most LIVE_RUNS_PER_LOAD times per page load, once per
        set of pictures, never while another request waits."""
        from .noregion import LIVE_RUNS_PER_LOAD, live, live_note
        p, self.noregion_pending = self.noregion_pending, None
        if not p:
            return
        key, nr = p
        runs = self.noregion_runs
        if runs["key"] != key:
            runs.update(key=key, n=0, seen=set())
        sig = tuple(d["chain"][0] for d in nr["live"] if d["chain"])
        if sig in runs["seen"] or runs["n"] >= LIVE_RUNS_PER_LOAD:
            return
        if not self.jobs.empty() or self.stale(job):
            self.log("no region, live (D-227): not read (a request is waiting)")
            return
        runs["n"] += 1
        runs["seen"].add(sig)
        from .interact import load_key
        try:
            with self.stage(job, "no-region diagnostic"):
                if load_key(self.browser.cdp) != key:
                    self.log("no region, live (D-227): not read (another page load)")
                    return
                res = live(self.browser.cdp, World.of(self.browser.cdp), nr)
        except Exception as e:
            self.log(f"no region, live (D-227): not read ({type(e).__name__})")
            return
        self.log(live_note(res))

    # ------------------------------------------------ stages, deadline, watchdog
    def check(self, job):
        if self.stale(job):
            raise Abandoned()
        if time.monotonic() > self.cur["deadline"]:
            raise Overdue()

    @contextmanager
    def stage(self, job, name):
        """A step that may take long: checked against STOP and the deadline before it
        starts, logged when it starts and when it ends, and watched while it runs. A stage
        inside another (the captures of an interaction) gives the watch back to the outer one."""
        self.check(job)
        cur = self.cur
        t = time.monotonic()
        outer = cur.get("stage"), cur.get("t_stage")
        cur["stage"], cur["t_stage"] = name, t
        self.log(f"{name}: started" + (f" {job['url']}" if name == "load" else ""))
        try:
            yield
        finally:
            cur["stage"], cur["t_stage"] = outer
        self.log(f"{name}: {int((time.monotonic() - t) * 1000)} ms")

    def watch(self):
        """Ends the session's renderer processes when a request is blocked in Chromium
        (a page script that never yields, a step that never answers) after it was
        abandoned or past its deadline. Playwright's calls belong to the worker thread and
        cannot be interrupted from here; with its renderer gone, the blocked call fails and
        the next request opens a new tab."""
        while not self.closing.wait(WATCH_S):
            cur = self.cur
            if not cur or cur["ended"] or cur["stage"] is None:
                continue
            now = time.monotonic()
            reason = None
            if self.stale(cur["job"]) and not cur["job"].get("soft"):
                cur.setdefault("stale_at", now)
                if now - cur["stale_at"] >= CANCEL_GRACE_S:
                    reason = "abandoned"
            elif now > cur["deadline"] + KILL_GRACE_S:
                reason = "deadline"
            if reason:
                cur["ended"] = reason
                n = self.end_renderers()
                self.log(f"watchdog: {cur['stage']} still running {now - cur['t_stage']:.1f} s after "
                         f"{'the request was abandoned' if reason == 'abandoned' else 'its deadline'}; "
                         f"{n} renderer processes ended")

    def end_renderers(self):
        """SIGKILL to the renderer processes of this session's browser only: processes
        whose command line says --type=renderer and whose parent chain reaches the
        browser process. Returns how many."""
        bpid, n = self.browser_pid, 0
        if not bpid:
            return 0
        for d in os.listdir("/proc"):
            if not d.isdigit():
                continue
            pid = int(d)
            try:
                with open(f"/proc/{pid}/cmdline", "rb") as f:
                    if b"--type=renderer" not in f.read():
                        continue
                q, ok = pid, False
                for _ in range(8):
                    with open(f"/proc/{q}/status") as f:
                        q = int(next(ln for ln in f if ln.startswith("PPid:")).split()[1])
                    if q == bpid:
                        ok = True
                        break
                    if q <= 1:
                        break
                if ok:
                    os.kill(pid, signal.SIGKILL)
                    n += 1
            except (OSError, StopIteration, ValueError):
                continue
        return n

    def stale(self, job):
        return job["gen"] != self.current_gen()

    def handle(self, job):
        """job: gen, url, alt (http alternative or None), reload, referer."""
        from .convert import Converter, capture
        self.check(job)
        b = self.browser
        b.guard.resume()
        t0 = time.monotonic()
        if not job["reload"] and same_document(self.tab_url, job["url"]) \
                and urldefrag(self.tab_url)[1] == urldefrag(job["url"])[1]:
            note = "relayout"
            with self.stage(job, "layout"):
                size = self.fit_viewport()
        else:
            self.tab_url = None
            with self.stage(job, "load"):
                err = self.navigate(job)
            self.check(job)
            if err:
                self.log(f"load failed (network): {err}")
                self.post(Result(job["gen"], error=err, kind="network"))
                return
            self.tab_url = b.page.url
            note = f"load {int((time.monotonic() - t0) * 1000)} ms"
            with self.stage(job, "layout"):
                size = self.fit_viewport()
        page, st, cap, tm, size, note, (t1, t2, t3), key = self.capture_loop(job, size, note)
        self.check(job)
        mem = b.memory_kib()
        self.log(f"{cap['url']}: {note}, capture {int((t2 - t1) * 1000)} ms {tm}, "
                 f"convert {int((t3 - t2) * 1000)} ms; {cap.get('revealed', 0)} content-visibility:auto "
                 f"revealed; {len(page.objects)} objects "
                 f"({st['rects']} rects, {st['texts']} texts, {st['images']} images), "
                 f"{st['chars']} chars, {st['replaced_chars']} replaced, "
                 f"{st['fallback_glyphs']} fallback glyphs, {st['icon_runs']} icon-font runs omitted, "
                 f"{st['clipped_out']} clipped out, {st['frame_documents']} frame documents in the snapshot, "
                 f"lazy images {lazy_note(cap)}; "
                 f"{st['bitmaps']} bitmaps {st['bitmap_kinds']} ({st['bitmap_reused']} reused, "
                 f"not captured {st['not_captured'] or 0}, {st['capture_failed']} capture failures, "
                 f"{st['bitmap_bytes']} bytes stored; "
                 f"{st.get('captures', 0)} captures of {st.get('captured_px', 0)} px in {st.get('capture_ms', 0)} ms"
                 f"{tiles_note(st)}; "
                 f"store {len(self.store.entries)} images, {self.store.stored_bytes()} bytes, "
                 f"{self.store.stats['encoded']} encoded in {self.store.stats['encode_ms']:.0f} ms), "
                 f"{st['links']} links in {st['regions']} regions ({st['regions_covered']} covered), "
                 f"{st.get('anchors', 0)} fragment targets{layers_note(st)}{bg_note(st)}{flat_note(st)}{label_note(st)}; "
                 f"{st['unknown_colors']} unknown colours, {st['transparent_text']} transparent text runs, "
                 f"{st['effect_text']} as bitmaps, {st['stroke_text']} stroked; "
                 f"page {page.w // 64}x{page.h // 64} px; Chromium {mem // 1024} MB, "
                 f"server {own_rss_kib() // 1024} MB resident")
        self.log(f"{cap['url']}: outcome: {outcome(self.nav if note != 'relayout' else None, st, note)}")
        self.post(Result(job["gen"], page=page, url=cap["url"], size=size, load=key))

    def capture_loop(self, job, size, note, acquire=True, cancel=None):
        """Captures and converts the page in the tab (laid out for size): returns (page,
        statistics, capture, timings, size, note, (t1, t2, t3), page load). acquire: True, the
        lazy images are acquired first (C1: a load); "light", the light acquisition of a refresh
        or late recapture (D-200: images made eager and the ones loading waited for, no scroll
        pass); None or False, none. Either way at most once per layout (a recapture because the
        page moved does not acquire again), within min(ACQUIRE_MAX_S, the time left before the
        job's deadline - CAPTURE_RESERVE_S); a light one is not repeated after a relayout.
        cancel: a function that stops the bitmap capture."""
        from .convert import Converter, capture
        # A RESIZE that arrives during the capture or conversion is followed here: the
        # work is done again at the newest size (at most MAX_RELAYOUTS times; the
        # session checks the size of the result once more, D-097).
        b = self.browser
        relayouts = recaptures = 0
        mode = acquire
        acquired = None                     # lazy images: once per layout, not for a recapture (R1)
        while True:
            from .interact import load_key
            t1 = time.monotonic()
            with self.stage(job, "capture"):
                key = load_key(b.cdp)       # answered by the renderer: inside a watched stage
                self.targets.page_load(key)
                self.frame_sessions.page_load(key)
                from .convert import ACQUIRE_MAX_S, CAPTURE_RESERVE_S
                left = self.cur["deadline"] - time.monotonic() if self.cur else ACQUIRE_MAX_S + CAPTURE_RESERVE_S
                cap, tm = capture(b.page, b.cdp, natural=getattr(self.a, "log_images", False),
                                  acquire_s=max(0.0, min(ACQUIRE_MAX_S, left - CAPTURE_RESERVE_S)) if acquire else None,
                                  scroll=acquire is True)
                if self.interaction and getattr(self.a, "frames", "off") == "show":
                    # D-214: the frames' documents, right after the snapshot (regions inside frames)
                    from .frames import report, scan
                    try:
                        cap["frame_scan"] = scan(b.page, b.cdp, self.frame_sessions)
                        for line in report(cap["frame_scan"]):
                            self.log(line)
                    except Exception as e:
                        self.log(f"frames: not read ({type(e).__name__}); no regions inside frames")
            if acquire:
                acquire, acquired = None, cap.get("lazy")
            elif cap.get("lazy") is None:
                cap["lazy"] = acquired
            t2 = time.monotonic()
            with self.stage(job, "convert"):
                fonts, face_info, policy, limits, *rest = self.convert_args
                if self.store is None:
                    from swcore.imgsrc import CandidateStore
                    self.store = CandidateStore(policy, limits)
                conv = Converter(fonts, face_info, policy, limits, self.store, rest[0] if rest else None,
                                 interaction=self.interaction, targets=self.targets,
                                 frames=getattr(self.a, "frames", "off"))
                conv.prepare(cap, page=b.page, cdp=b.cdp, deadline=self.cur["deadline"] if self.cur else None,
                             cancel=cancel)
                page, st = conv.to_page(cap, cap["url"])
                self.store.page_done()
                if st["frames"]["elements"] or st["frame_documents"]:
                    self.log(frames_note(st))
            t3 = time.monotonic()
            self.check(job)
            # The bitmaps are cut from the live page after the snapshot; each one's owner was
            # checked just before and after its tile (P3, D-191 R1). Moved ones got no pixels:
            # captured again once, then sent as placeholders, never as a mismatched crop.
            moved = st.get("not_verified", {}).get("moved", 0)
            if moved:
                if recaptures < MAX_RECAPTURES:
                    recaptures += 1
                    self.log(f"layout changed during the capture ({moved} bitmaps not where the snapshot "
                             f"had them): capturing again")
                    note += ", captured again (the layout changed)"
                    continue
                self.log(f"layout changed again during the second capture: {moved} bitmaps not where the "
                         f"snapshot had them, sent as placeholders")
                note += f", {moved} bitmaps not shown (the page kept moving)"
            if self.frame_recovery(job, st, key, t3 - t1, cap.get("frame_scan")):
                continue
            if tuple(self.viewport()) == size or relayouts + 1 >= MAX_RELAYOUTS:
                nr = st.get("noregion")
                if nr and nr.get("pictures"):
                    from .noregion import note as noregion_note
                    self.log(noregion_note(nr))
                self.noregion_pending = (key, nr) if nr and nr.get("live") else None
                break
            relayouts += 1
            acquire = mode is True      # a load acquires again for the new layout; a light one does not
            note += f", laid out again for {self.viewport()[0]}x{self.viewport()[1]}"
            with self.stage(job, "layout"):
                size = self.fit_viewport()
        return page, st, cap, tm, size, note, (t1, t2, t3), key

    def capture_for(self, job, acquire):
        """(page, size, page load) of the page in the tab as it is now, for an interaction or a
        late recapture. acquire True: a load's acquisition (C1); False: the light one of a refresh
        or recapture (D-200 item 5: lazy images made eager, images loading waited for, no scroll
        pass, once per request). The bitmap capture stops as soon as the job is abandoned. The page is
        scrolled to the top first, as for a load: fixed elements then stand where a load's
        document has them, and a refresh differs only where the page does."""
        from .convert import SCROLL_AT_JS, SCROLL_TO_JS
        size = self.fit_viewport()
        w_ = World.of(self.browser.cdp)
        w_.fresh()
        if w_.run(SCROLL_AT_JS) != [0, 0]:
            w_.run(SCROLL_TO_JS, [0, 0])
            settle(self.browser.page, world=w_)
        page, st, cap, tm, size, note, (t1, t2, t3), key = self.capture_loop(
            job, size, "", acquire=True if acquire else "light", cancel=lambda: self.stale(job))
        self.tab_url = cap["url"]
        self.last_stats = st
        self.last_fscan, self.last_cap_gen, self.last_cost = cap.get("frame_scan"), job["gen"], t3 - t1
        self.log(f"captured again: {len(page.objects)} objects, {st['regions']} regions "
                 f"({st.get('controls', 0)} controls), capture {int((t2 - t1) * 1000)} ms {tm}, "
                 f"convert {int((t3 - t2) * 1000)} ms{note}{tiles_note(st)}{layers_note(st)}"
                 f"{paint_note(st)}{bg_note(st)}{flat_note(st)}{label_note(st)}; lazy images {lazy_note(cap)}")
        return page, size, key

    def interact(self, job):
        """A CLICK or INPUT_TEXT (PROTOCOL.md 10.12 steps 4 to 6): its answer is posted, unless
        the session abandoned it."""
        from .interact import Interaction, FAILED, STALE, OUTCOME_NAMES
        ia = Interaction(self, job)
        try:
            with self.stage(job, "interaction"):
                ans = ia.run()
        except Exception as e:
            what = f"{type(e).__name__}: {str(e).splitlines()[0] if str(e) else ''}"
            if isinstance(e, Abandoned) or self.stale(job) or self.cur["ended"] == "abandoned":
                self.log(f"interaction {job['seq']}: abandoned")
                return
            if isinstance(e, Overdue) or self.cur["ended"] == "deadline":
                self.log(f"interaction {job['seq']}: deadline passed ({what})")
            else:
                self.log(f"interaction {job['seq']}: internal error ({what})")
            ans = ia.answer(FAILED if ia.dispatched else STALE)
        try:
            ans["settle"] = self.settle_plan(job, ans)
        except Exception as e:          # the watch is an addition: never the interaction's failure
            self.settle_watching = None
            self.log(f"settle watch (D-232): not planned ({type(e).__name__})")
        self.log(f"interaction {job['seq']}: {OUTCOME_NAMES[ans['outcome']]}"
                 + (f", {ans['doc']} document" if ans.get("doc") else "")
                 + (", fragment" if ans.get("fragment") else "")
                 + (", not submitted" if ans.get("flags") else "")
                 + f", {time.monotonic() - job['origin']:.2f} s after receipt")
        self.post(Result(job["gen"], page=ans.get("page"), url=ans.get("url"), size=ans.get("size"),
                         load=ans.get("load"), error=ans.get("error"), interaction=ans))

    # ------------------------------------------------ the automatic refresh (D-232, 10.13.2)
    def settle_plan(self, job, ans):
        """D-232: after an interaction answered REFRESHED or NO_CHANGE without a new page load, the
        frames to watch for the automatic refresh, or None. Watched: the frames of its last capture
        left without regions because they changed while their pixels were taken (D-214), when they
        had regions in the document shown before the interaction or contain its target; and the
        frames that contain its target, read unchanged, for SETTLE_ARMING_S (a change that starts
        late). Never a frame no capture of this page load read since its last watch ended while it
        still changed; at most SETTLE_FRAMES_MAX frames. After SETTLE_PER_LOAD watches of the page load
        ended with frames still changing, none (D-233: watches cancelled by the client or ended
        otherwise do not count; they cost a few readings each, and one per interaction at most).
        The watch is kept here; the session learns its id and size only."""
        from .interact import NO_CHANGE, REFRESHED
        self.settle_watching = None
        if not self.interaction or getattr(self.a, "frames", "off") != "show":
            return None
        if ans.get("outcome") not in (NO_CHANGE, REFRESHED) or ans.get("doc") not in (None, "refresh"):
            return None
        fscan, st = self.last_fscan, self.last_stats
        if fscan is None or st is None or self.last_cap_gen != job["gen"] or "frames_changed" not in st:
            return None
        key = ans.get("load") or job.get("load")
        docs = {fd.frame_id: fd for fd in fscan.docs}
        had = set()
        for info in (getattr(job.get("shown"), "targets", None) or {}).values():
            if len(info) > 2 and info[2]:
                had.update(c["frame"] for c in info[2]["chain"])
        chain = [c["frame"] for c in job["frame"]["chain"]] if job.get("frame") else []
        wu = self.watch_unstable
        known = wu["ids"] if wu["key"] == key else set()
        left = [f for f, has_regions in st["frames_changed"].items()
                if has_regions and (f in had or f in chain) and f in docs and f not in known]
        arming = [f for f in chain if f not in left and f in st.get("frames_stable", ()) and f in docs
                  and f not in known]
        if not left and not arming:
            return None
        wl = self.watch_loads
        if wl["key"] != key:
            wl.update(key=key, n=0)
        if wl["n"] >= SETTLE_PER_LOAD:
            self.log(f"settle watch (D-233): not planned, {SETTLE_PER_LOAD} watches in this page load ended with "
                     f"frames still changing")
            return None
        frames = {}
        for f in (left + arming)[:SETTLE_FRAMES_MAX]:
            frames[f] = {"fd": docs[f], "mode": "left" if f in left else "arming",
                         "shown": None if f in left else docs[f].digest, "last": None, "since": None, "dirty_at": None}
        self.watch_ids += 1
        self.watch_stats["watches"] += 1
        self.settle_watching = {"id": self.watch_ids, "load": key, "seq": job.get("seq"), "frames": frames, "refreshes": 0,
                      "captures": 0, "unchanged": 0, "readings": 0, "read_s": 0.0, "capture_s": 0.0, "cpu_s": 0.0,
                      "cost": max(0.3, self.last_cost or 0.0), "t0": time.monotonic(), "gone": 0}
        n_left = sum(1 for v in frames.values() if v["mode"] == "left")
        self.log(f"settle watch (D-232): planned for interaction {job.get('seq')}: {n_left} frames left without "
                 f"regions, {len(frames) - n_left} of the click's frames for {SETTLE_ARMING_S:g} s")
        return {"id": self.watch_ids, "frames": len(frames)}

    def settle_watch(self, job):
        """D-232: one turn of the settle watch (a soft job: its gen is the session's watch). Reads
        the watched frames until a refresh is taken, another job waits (paused: the session
        submits the next turn when the worker is idle again), the watch ends, or the session
        cancels it (stale: nothing is posted). Posts Result(settle=...)."""
        W = self.settle_watching
        if W is None or W["id"] != job.get("id"):
            self.post(Result(job["gen"], settle={"state": "done", "why": "no watch"}))
            return
        t_cpu = time.thread_time()
        out = None
        try:
            with self.stage(job, "settle watch"):
                out = self.settle_turn(job, W)
        except Abandoned:
            out = None
        except Overdue:
            out = {"state": "done", "why": "the window ended"}
        except Exception as e:
            if self.stale(job):
                out = None
            else:
                out = {"state": "done", "why": f"ended ({type(e).__name__})"}
        finally:
            W["cpu_s"] += time.thread_time() - t_cpu
        if out is None or self.stale(job):
            self.settle_end(W, "cancelled by a request", "cancelled")
            return
        if out["state"] == "done":
            self.settle_end(W, out["why"], "expired" if out.get("expired") else None)
        elif out["state"] == "refresh" and out.get("last"):
            self.settle_end(W, f"{W['refreshes']} refreshes", None)
        self.post(Result(job["gen"], page=out.get("page"), url=out["page"].url if out.get("page") else None,
                         size=out.get("size"), load=out.get("load"), settle=out))

    def settle_end(self, W, why, counter):
        """The watch W ends: logged with its counters and the session's."""
        if self.settle_watching is W:
            self.settle_watching = None
        ws = self.watch_stats
        if counter:
            ws[counter] += 1
        wl = self.watch_loads
        if counter == "expired" and wl["key"] == W["load"]:
            wl["n"] += 1                    # D-233: only these count toward SETTLE_PER_LOAD
        read_ms, cap_ms, cpu_ms = int(W["read_s"] * 1000), int(W["capture_s"] * 1000), int(W["cpu_s"] * 1000)
        ws["readings"] += W["readings"]
        ws["captures"] += W["captures"]
        ws["read_ms"] += read_ms
        ws["capture_ms"] += cap_ms
        ws["cpu_ms"] += cpu_ms
        self.log(f"settle watch (D-232): ended for interaction {W['seq']}: {why}; {W['refreshes']} refreshes, "
                 f"{W['captures']} captures, {W['readings']} readings ({read_ms} ms), captures {cap_ms} ms, "
                 f"server CPU {cpu_ms} ms, {int((time.monotonic() - W['t0']) * 1000)} ms in all (session: "
                 f"{ws['watches']} watches, {ws['refreshes']} refreshes, {ws['unchanged']} unchanged, "
                 f"{ws['cancelled']} cancelled, {ws['expired']} expired, {ws['readings']} readings, "
                 f"{ws['captures']} captures, CPU {ws['cpu_ms']} ms)")

    def settle_turn(self, job, W):
        """Readings every SETTLE_SAMPLE_S (SETTLE_SLOW_SAMPLE_S once SETTLE_SLOW_AFTER_S have passed
        since the result) of the frames still watched, each only its digest (frames.read_digest:
        nothing in the page is changed). A frame is dirty when its digest is not the one of the
        document the client has ("left" frames: unknown, so dirty), and holds still when read
        unchanged for SETTLE_QUIET_S. A capture is taken when a dirty frame holds still and every
        other dirty one holds still too or has changed for SETTLE_CONTINUOUS_S without holding
        still. "arming" frames not dirty by SETTLE_ARMING_S are dropped; a frame that cannot be
        read is dropped."""
        from .interact import load_key
        b = self.browser
        if load_key(b.cdp) != W["load"]:
            return {"state": "done", "why": "another page load"}
        origin, end = job["origin"], job["origin"] + SETTLE_WINDOW_S
        while True:
            if self.stale(job):
                raise Abandoned()
            if not self.jobs.empty():
                return {"state": "paused"}
            now = time.monotonic()
            age = now - origin
            for f, v in list(W["frames"].items()):
                if v["mode"] == "arming" and age > SETTLE_ARMING_S and (v["last"] is None or v["last"] == v["shown"]):
                    del W["frames"][f]
            if not W["frames"]:
                return {"state": "done", "why": "nothing changed" if not W["refreshes"] else "no further change"}
            if now + W["cost"] > end - SETTLE_MARGIN_S:
                moving = [f for f, v in W["frames"].items() if v["last"] != v["shown"]]
                if moving:
                    wu = self.watch_unstable
                    if wu["key"] != W["load"]:
                        wu.update(key=W["load"], ids=set())
                    wu["ids"].update(moving)
                return {"state": "done", "expired": bool(moving),
                        "why": f"{len(moving)} frames still changing at the end of the window" if moving
                        else "the window ended"}
            t_r = time.monotonic()
            got = self.frame_digests([v["fd"] for v in W["frames"].values()])
            t_e = time.monotonic()
            W["readings"] += 1
            W["read_s"] += t_e - t_r
            for f, v in list(W["frames"].items()):
                d = got.get(f)
                if d is None:
                    del W["frames"][f]
                    W["gone"] += 1
                    continue
                if d != v["last"]:
                    v["last"], v["since"] = d, t_e
                if d != v["shown"]:
                    if v["dirty_at"] is None:
                        v["dirty_at"] = t_e
                    v["mode"] = "left" if v["mode"] == "arming" else v["mode"]
                else:
                    v["dirty_at"] = None
            dirty = [f for f, v in W["frames"].items() if v["last"] != v["shown"]]
            quiet = [f for f in dirty if t_e - W["frames"][f]["since"] >= SETTLE_QUIET_S]
            cont = [f for f in dirty if f not in quiet and t_e - W["frames"][f]["dirty_at"] >= SETTLE_CONTINUOUS_S]
            if quiet and len(quiet) + len(cont) == len(dirty):
                if W["captures"] >= SETTLE_CAPTURES_MAX:
                    return {"state": "done", "why": f"{SETTLE_CAPTURES_MAX} captures"}
                out = self.settle_capture(job, W, quiet)
                if out is not None:
                    return out
                continue
            step = SETTLE_SAMPLE_S if age < SETTLE_SLOW_AFTER_S else SETTLE_SLOW_SAMPLE_S
            time.sleep(max(0.0, step - (time.monotonic() - t_r)))

    def settle_capture(self, job, W, quiet):
        """A light capture once frames hold still (capture_for, as the late recapture's: D-214's
        checks apply). Returns the refresh to post, the watch's end, or None to go on reading:
        the capture was incomplete, the frames that held still changed during it, or it shows
        what the client has. The refresh is taken only if every TEXT_INPUT region of the document
        the client has is unchanged in it (target, action, flags, value: an open text entry is
        then kept, 10.14), and differs visibly."""
        from .interact import same_page
        W["captures"] += 1
        t0 = time.monotonic()
        page, size, key = self.capture_for(job, acquire=False)
        dt = time.monotonic() - t0
        W["capture_s"] += dt
        W["cost"] = max(W["cost"], dt)
        st = self.last_stats
        if key != W["load"]:
            return {"state": "done", "why": "another page load"}
        if st.get("capture_stopped") or st.get("not_verified", {}).get("moved"):
            self.log("settle watch (D-232): the capture was not complete; reading on")
            return None
        docs = {fd.frame_id: fd for fd in (self.last_fscan.docs if self.last_fscan is not None else ())}
        stable, changed = st.get("frames_stable", set()), st.get("frames_changed", {})
        shown = {}
        for f in list(W["frames"]):
            if f in stable and f in docs:
                shown[f] = docs[f].digest
            elif f in changed:
                shown[f] = None
            else:
                del W["frames"][f]          # no longer drawn (hidden, scrolled away, removed)
                W["gone"] += 1
        if not any(f in stable for f in quiet):
            self.log(f"settle watch (D-232): the {len(quiet)} frames that held still changed during the capture; "
                     f"reading on")
            return None
        if text_regions(page) != text_regions(job["shown"]):
            return {"state": "done", "why": "a text field differs from the document shown: no refresh"}

        def commit():
            for f, d in shown.items():
                if f in W["frames"]:
                    v = W["frames"][f]
                    v["shown"], v["fd"] = d, docs.get(f, v["fd"])
                    v["dirty_at"] = None if v["last"] == d else v["dirty_at"]
                    if v["mode"] == "arming":
                        v["mode"] = "left"      # watched to the window's end from now on
        if same_page(page, job["shown"]):
            commit()
            W["unchanged"] += 1
            self.watch_stats["unchanged"] += 1
            self.log("settle watch (D-232): the frames hold still and the page shows what the client has; "
                     "reading on")
            return None
        commit()
        W["refreshes"] += 1
        self.watch_stats["refreshes"] += 1
        self.log(f"settle watch (D-232): refresh {W['refreshes']} of {SETTLE_REFRESHES_MAX} for interaction "
                 f"{W['seq']}: {len(quiet)} frames held still, capture {int(dt * 1000)} ms, "
                 f"{int((time.monotonic() - job['origin']) * 1000)} ms after the result")
        return {"state": "refresh", "page": page, "size": size, "load": key,
                "last": W["refreshes"] >= SETTLE_REFRESHES_MAX}

    def recapture(self, job):
        """The late recapture (PROTOCOL.md 10.13): a page of the same page load, posted only
        if it differs visibly from the document shown and was captured completely; nothing
        is posted when the job is abandoned or late (the session drops it then anyway)."""
        from .interact import load_key, same_page
        try:
            with self.stage(job, "recapture"):
                if load_key(self.browser.cdp) != job["load"]:
                    self.log("late recapture: the page navigated by itself; nothing sent")
                    return
                page, size, key = self.capture_for(job, acquire=False)
            st = self.last_stats
            if st.get("capture_stopped") or st.get("not_verified", {}).get("moved") or key != job["load"]:
                self.log("late recapture: the capture was not complete; nothing sent")
                return
            if same_page(page, job["shown"]):
                self.log("late recapture: no visible change")
                return
            self.check(job)
            self.post(Result(job["gen"], page=page, url=page.url, size=size, load=key, recapture=True))
        except Exception as e:
            what = f"{type(e).__name__}: {str(e).splitlines()[0] if str(e) else ''}"
            self.log("late recapture: " + ("cancelled" if isinstance(e, Abandoned) or self.stale(job)
                                           else f"ended ({what})"))

    def fit_viewport(self):
        """Sets the tab to the latest client viewport (a RESIZE may arrive during a load)
        and lets the page lay itself out again; returns that (w, h)."""
        b = self.browser
        w, h = self.viewport()
        if (b.page.viewport_size or {}) != {"width": w, "height": h}:
            b.resize(w, h)
            w_ = World.of(b.cdp)
            w_.fresh()
            settle(b.page, world=w_)
        return (w, h)

    def navigate(self, job):
        """Loads the job's URL. Only an initial pre-TLS refusal can permit HTTP (D-217)."""
        from playwright.sync_api import Error as PlaywrightError, TimeoutError as PlaywrightTimeout
        b = self.browser
        self.nav = None
        url, alt = job["url"], job.get("alt")
        while True:
            if self.stale(job):
                return "stopped"
            b.fresh_page()
            b.guard.take()
            nav0 = b.nav_requests
            try:
                left = self.cur["deadline"] - time.monotonic() if self.cur else self.a.load_timeout
                r = b.page.goto(url, wait_until="load",
                                timeout=max(1000, min(self.a.load_timeout, left) * 1000),
                                referer=job.get("referer") or None)
            except PlaywrightTimeout:
                if b.page.url in ("about:blank", ""):
                    return f"no answer within {self.a.load_timeout} s"
                self.log(f"{url}: load event not reached in {self.a.load_timeout} s, showing what arrived")
                return None
            except PlaywrightError as e:
                first, events = str(e).splitlines()[0], b.guard.take()
                if not alt or b.nav_requests != nav0 + 1 or not initial_refusal(url, first, events):
                    return explain(first, events)
                url, alt = alt, None
                continue
            self.nav = main_document(r)
            if r is not None and r.headers.get("x-splitweb-refused") == "1":
                ev = [t for k, t in b.guard.take() if k == "refused"]
                return refusal(ev)
            self.log(f"main document: {describe_chain(self.nav)}")
            try:
                b.page.wait_for_load_state("networkidle", timeout=SETTLE_MAX_MS)
            except PlaywrightTimeout:
                pass
            return None


NEAR_EMPTY_CHARS = 64      # an HTTP 200 page with fewer characters and no images ...


def tiles_note(st):
    """The viewport capture of a document, for the log (D-191 C2)."""
    if "tiles" not in st:
        return ""
    out = (f" ({st['tiles']} tiles, {st['overlays']} fixed or sticky; {st.get('anchors', 0)} owners verified "
           f"in {st.get('checks', 0)} checks, {st.get('relocated', 0)} bitmaps taken where their owner had moved to, "
           f"{st.get('moved', 0)} bitmaps moved, "
           f"{st.get('unreachable', 0)} unreachable by scrolling")
    if st.get("capture_stopped"):
        out += f", capture stopped: {st['capture_stopped']}"
    return out + ")"


def layers_note(st):
    """The viewport-fixed layers of a document, for the log: how many were emitted, with how many
    objects, and the fixed elements kept in the document by reason (counts only)."""
    fb = st.get("layer_fallbacks") or {}
    if not st.get("layers") and not fb:
        return ""
    why = ", ".join(f"{n} {k}" for k, n in fb.items())
    return f"; {st.get('layers', 0)} fixed layers ({st.get('layered_objects', 0)} objects)" + (
        f", {why} left in the document" if why else "")


def paint_note(st):
    """D1: the bitmaps of a capture by kind and the boxes clipped out, for the lines of captures
    other than a load (whose line has them already)."""
    return (f"; {st.get('bitmaps', 0)} bitmaps {st.get('bitmap_kinds') or {}} "
            f"({st.get('bitmap_reused', 0)} reused, not captured {st.get('not_captured') or 0}), "
            f"{st.get('clipped_out', 0)} clipped out")


def bg_note(st):
    """D2: boxes with CSS background images (url(), image-set(), gradients, other) and how many
    the conversion does not draw, with or without content painted over them; counts, element
    names from a fixed set and areas only, never URLs."""
    b = st.get("bg_images")
    if not b or not b.get("boxes"):
        return ""
    out = (f"; background images: {b['boxes']} boxes ({b['in_view']} in view, {b['pseudo']} pseudo-elements), "
           f"layers {b['layers']}, {b['in_bitmap']} inside bitmaps, {b['text_clip']} clipped to text, "
           f"{b['candidates']} candidates ({b['bare']} bare, {b['with_content']} with content over them) "
           f"{b['by_element']}, {b['area']} px2, {b['ms']} ms")
    r = st.get("bg_render")
    if r and r.get("candidates"):
        out += (f"; background bitmaps (D-223): {r['eligible']} eligible of {r['candidates']}, "
                f"excluded {r['excluded']}, {r['requested']} requested ({r['px']} px), {r.get('drawn', 0)} drawn, "
                f"refused {r.get('refused') or {}}, {r.get('images', 0)} images, {r.get('encoded_bytes', 0)} bytes "
                f"encoded at least, {r.get('stored_bytes', 0)} stored, {r.get('decoded_bytes', 0)} decoded, {r.get('ms', 0)} ms")
    f = st.get("bg_fill")
    if f and f.get("considered"):
        rest = {k: v for k, v in f.items() if k not in ("considered", "filled", "ms")}
        out += f"; gradient fills (D-224): {f['filled']} of {f['considered']} {rest}, {f.get('ms', 0)} ms"
    return out


def label_note(st):
    """D-225: labels of checkboxes, radio buttons and buttons, and controls nobody can see
    (counters only, main document then frames)."""
    def part(lb):
        if not lb or not (lb.get("labels") or lb.get("invisible_controls")):
            return ""
        return (f"{lb.get('labels', 0)} labels, {lb.get('with_regions', 0)} with regions {lb.get('kinds') or {}}, "
                f"excluded {lb.get('excluded') or {}}, invisible controls {lb.get('invisible_controls') or {}} "
                f"(labelled {lb.get('invisible_labelled') or {}})")
    main, fr = part(st.get("labels")), part(st.get("frame_labels"))
    if not main and not fr:
        return ""
    return "; labels (D-225): " + (main or "none") + (f"; in frames: {fr}" if fr else "")


def flat_note(st):
    """D3: captured bitmaps whose pixels are a single colour, by kind, and the state of their
    element or its ancestors (translucent, with a transition, animated)."""
    f = st.get("flat_bitmaps")
    if not f or not f.get("checked"):
        return ""
    return (f"; {f['count']} flat bitmaps of {f['checked']} checked {f['kinds']} "
            f"({f['translucent']} translucent, {f['transitions']} with transitions, {f['animated']} animated), "
            f"{f['ms']} ms")


def unloaded_note(cap):
    """How many images were unloaded at the capture, and why (F2 a): still loading, or without a
    source; how many of them lie below the scroll pass's height; the page's height then."""
    sp = cap.get("unloaded_split") or {}
    out = f"{cap.get('unloaded', 0)} unloaded at capture"
    if "height" not in sp:
        return out
    parts = [f"{sp.get('loading', 0)} loading", f"{sp.get('nosrc', 0)} without a source"]
    if sp.get("below") is not None:
        parts.append(f"{sp['below']} below the pass")
    return out + f" ({', '.join(parts)}; height {sp['height']} at marking)"


def lazy_note(cap):
    """The lazy-image acquisition of a capture, for the log (D-191 C1)."""
    lz = cap.get("lazy")
    if not lz:
        return "not acquired"
    ps = lz.get("pass")
    if lz.get("light"):
        out = (f"{lz.get('eager', 0)} made eager, {lz.get('waited', 0)} loading waited for "
               f"({', '.join('timed out' if m < 0 else f'{m} ms' for m in lz.get('wait_ms', ())) or 'no wait'}), no scroll pass, "
               f"{unloaded_note(cap)}, {lz.get('ms', 0)} ms")
        return out + (f" (stopped: {lz['error']})" if lz.get("error") else "")
    out = f"{lz.get('eager', 0)} made eager, " + (
        f"scroll pass {ps['steps']} steps {ps['ms']} ms height {ps['h0']}->{ps['h1']}, " if ps else "no scroll pass, ")
    out += f"{unloaded_note(cap)}, {lz.get('ms', 0)} ms"
    if lz.get("error"):
        out += f" (stopped: {lz['error']})"
    return out


def main_document(r):
    """The main document's HTTP answer: {"status", "chain": [(status, url), ...]} from the
    first request to the last, or None when there was no HTTP response (Playwright gives
    None for some same-document navigations)."""
    if r is None:
        return None
    chain, q = [], r.request
    while q is not None:
        resp = r if q is r.request else q.response()
        chain.append((resp.status if resp is not None else None, q.url))
        q = q.redirected_from
    return {"status": r.status, "chain": chain[::-1]}


def describe_chain(nav):
    if not nav:
        return "no HTTP response"
    hops = " -> ".join(f"{st if st is not None else '?'} {url[:120]}" for st, url in nav["chain"])
    n = len(nav["chain"]) - 1
    return hops + (f" ({n} redirect{'s' if n != 1 else ''})" if n else "")


def outcome(nav, st, note):
    """What a converted page is, for the log: the transport succeeding is not by itself
    evidence of content (an HTTP 200 may carry an error message or a near-empty page)."""
    if note == "relayout" or nav is None:
        return "laid out again" if note == "relayout" else "page (no HTTP status)"
    status = nav["status"]
    if status >= 400:
        return f"upstream error, HTTP {status}: the site's own page is shown"
    if st["chars"] < NEAR_EMPTY_CHARS and not st["images"]:
        return (f"HTTP {status} with almost no content ({st['chars']} characters, no images): "
                f"possibly an error or a page that needs scripts or verification")
    return f"HTTP {status}, content"


def initial_refusal(url, message, events):
    """Require both Chromium and the guard to report a failed first connection.
    No TLS errors, redirects, unrelated guard traffic or ambiguous failures.
    Match the error token, never text in a URL or a Playwright call log."""
    code = message.removeprefix("Page.goto: ").partition(" ")[0]
    if code not in ("net::ERR_TUNNEL_CONNECTION_FAILED", "net::ERR_CONNECTION_REFUSED"):
        return False
    try:
        parsed = urlsplit(url)
        if parsed.scheme != "https" or not parsed.hostname or parsed.username is not None:
            return False
        host = f"[{parsed.hostname}]" if ":" in parsed.hostname else parsed.hostname
        authority = f"{host}:{parsed.port if parsed.port is not None else 443}"
    except ValueError:
        return False
    # Chromium can try the same CONNECT more than once for a single request.
    return bool(events) and all(e == ("connect_refused", authority) for e in events)


def refusal(texts):
    """What the client is told about the network guard's refusals."""
    if texts and all("cannot resolve" in t for t in texts):
        return "the name could not be resolved"
    if any("pinned test browser" in t for t in texts):
        return "refused: this server runs the pinned test browser, which opens local test pages only"
    return "refused: the address is not a public internet destination, or it is in the server's own network"


def explain(msg, events):
    refused = [t for k, t in events if k == "refused"]
    if refused and ("TUNNEL" in msg or "PROXY" in msg):
        return refusal(refused)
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


def text_regions(page):
    """D-232: the TEXT_INPUT regions of a page as the client compares them for an open text entry
    (ia_doc_end: target, action, flags, value)."""
    from .convert import P, TEXT_INPUT
    op = P().INTERACTIVE_REGION
    return {(o["target_node"], o["action"], o["flags"], o["text"])
            for o in (page.objects if page is not None else ()) if o["op"] == op and o["kind"] == TEXT_INPUT}
