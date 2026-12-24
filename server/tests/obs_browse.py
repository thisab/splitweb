"""The browsing server with test-only observation (D8.5): server/browse.py unchanged, plus
log lines that the concurrency harness (tests/d85run.py) reads. Nothing here changes what
the server decides or sends: each hook calls the original first and only logs afterwards;
a failure of the observation itself is logged and never reaches the session.

Added log lines, after each document's per-image records (the server's --log-images):
  d85 strategy {...}   the session's resizing statistics (imgresize.Strategy.stats), cumulative
  d85 records [...]    the document's per-image records (imgenc.record), with the resize result
and once per session, after Chromium has started:
  d85 chromium {...}   the pids of the session's Chromium processes (browser first)

Diagnostic mode, only with D85_DIAG=1 in the environment (never in an authoritative
resource measurement, D8-VALIDATION §9.6): every 2 s a line
  d85 diag {...}       resident set, glibc heap totals (mallinfo2: in use, free but kept, mmapped),
                       the number of malloc arenas (malloc_info), Python's allocated blocks,
                       session objects still alive (a weak set: no reference is kept), sessions
                       still running, threads
and, once each time no session has been running for 4 s, a diagnostic
gc.collect() between two such lines (tagged "before gc" and "after gc"), to tell objects
still reachable from cyclic garbage. These lines change nothing the server decides or sends,
but the collection does change the process's memory, so a diagnostic run's figures are not
the authoritative ones.

Point mode, with D85_DIAG=points and D85_DIAG_CTL=FILE (the repeated-burst diagnostic,
D8-VALIDATION §9.11): tracemalloc runs from start-up (one frame); automatic garbage
collections are observed through gc.callbacks (never triggered or tuned); session-owned
objects (session, worker, Chromium wrapper, planner, resizing strategy, pages) are counted
through weak sets. The harness appends "SEQ TAG" lines to FILE; for each the server logs
  d85 point {...}      process (RSS, private anonymous, threads), Python (tracemalloc current,
                       peak and own overhead, allocated blocks), live session-owned objects,
                       collector statistics and the full collections since the last point,
                       glibc heap and arenas (mallinfo2, malloc_info), Pillow's block statistics;
                       with a "full" tag also a tracemalloc snapshot summary (numpy's domain
                       and the largest source files)
and for the tag "final-gc", only: one point, one gc.collect(), one point, and the
referrer types of any session object still alive. Nothing else collects.

Cycle mode, with D85_DIAG=cycles and D85_DIAG_CTL=FILE (D8.7 stage D, D8-VALIDATION §11.1):
session-owned objects (session, worker, Chromium wrapper, network guard and its server,
planner, strategy, Playwright objects, candidate store, pages) are named through weak sets;
collections are only observed. For a "cycles" line in FILE the server logs
  d85 cycles {...}     which of them are live or cyclic garbage, the reference cycles that hold
                       them and what those reach (tests/cyclewalk.py)
Automatic collection is suspended for the walk alone, and nothing collects.

Light mode, with D85_DIAG=light and D85_DIAG_CTL=FILE (D8.7 C2 soak; never in C1): the light
observer of tests/obs_light.py. For each line in FILE the server logs
  d85 light {...}      process, glibc allocator, collector and session-object readings, or a
                       step of the final sequence (pre-diagnostic reading, cycle walk, the one
                       diagnostic collection), in that order only

Usage: as server/browse.py (same options), e.g.
  .venv/bin/python server/tests/obs_browse.py --plaintext --port 8094 --log-images ...
"""
import ctypes
import gc
import json
import os
import re
import sys
import threading
import time
import weakref
from pathlib import Path

SERVER = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SERVER))

import browse  # noqa: E402
from swcore import session as S  # noqa: E402

FIELDS = ("image_id", "kind", "w", "h", "fmt", "s", "l", "j", "q", "sampling", "preferred", "why",
          "chosen", "reason", "placeholder", "glyph", "decoded_cost", "resized", "encode_ms")


def _jsonable(v):
    if isinstance(v, (bytes, bytearray)):
        return v.hex()
    if isinstance(v, (tuple, list)):
        return [_jsonable(x) for x in v]
    if isinstance(v, dict):
        return {str(k): _jsonable(x) for k, x in v.items()}
    if isinstance(v, (str, int, float, bool)) or v is None:
        return v
    return repr(v)


_log_images = S.Session.log_images


def log_images(self, plan):
    _log_images(self, plan)
    try:
        st = getattr(self, "strategy", None)
        if st is not None:
            S.log(self.sid, "d85 strategy " + json.dumps(_jsonable(st.stats), sort_keys=True))
        recs = [{f: _jsonable(r.get(f)) for f in FIELDS} | {"key": _jsonable(r.get("key"))} for r in plan.records]
        S.log(self.sid, "d85 records " + json.dumps(recs, sort_keys=True))
    except Exception as e:      # observation only
        S.log(self.sid, f"d85 observation failed: {e!r}")


_after_hello = browse.BrowseSession.after_hello


def after_hello(self):
    _after_hello(self)
    try:
        procs = self.worker.browser.processes()
        S.log(self.sid, "d85 chromium " + json.dumps({"browser": self.worker.browser_pid, "procs": procs}))
    except Exception as e:
        S.log(self.sid, f"d85 observation failed: {e!r}")


S.Session.log_images = log_images
browse.BrowseSession.after_hello = after_hello

# ------------------------------------------------------------------ diagnostic mode

_SESSIONS = weakref.WeakSet()     # session objects not yet freed
_RUNNING = [0]                     # sessions whose run() has not returned


class _Mallinfo2(ctypes.Structure):
    _fields_ = [(n, ctypes.c_size_t) for n in ("arena", "ordblks", "smblks", "hblks", "hblkhd", "usmblks",
                                                "fsmblks", "uordblks", "fordblks", "keepcost")]


def _heap():
    """glibc heap totals and the number of arenas; None where unavailable."""
    out = {}
    try:
        libc = ctypes.CDLL(None)
        libc.mallinfo2.restype = _Mallinfo2
        m = libc.mallinfo2()
        out.update({"heap_from_system": m.arena, "heap_in_use": m.uordblks, "heap_free_kept": m.fordblks,
                    "mmapped": m.hblkhd, "mmapped_blocks": m.hblks, "top_releasable": m.keepcost})
        buf, size = ctypes.c_char_p(), ctypes.c_size_t()
        libc.open_memstream.restype = ctypes.c_void_p
        fp = libc.open_memstream(ctypes.byref(buf), ctypes.byref(size))
        if fp:
            libc.malloc_info(0, ctypes.c_void_p(fp))
            libc.fclose(ctypes.c_void_p(fp))
            xml = ctypes.string_at(buf, size.value).decode("ascii", "replace")
            libc.free(buf)
            out["arenas"] = len(re.findall(r"<heap nr=", xml))
    except (OSError, AttributeError, ValueError) as e:
        out["error"] = repr(e)
    return out


def _diag(tag=""):
    with open("/proc/self/statm") as f:
        rss = int(f.read().split()[1]) * os.sysconf("SC_PAGE_SIZE")
    d = {"tag": tag, "rss": rss, "py_blocks": sys.getallocatedblocks(), "live_sessions": len(_SESSIONS),
         "running_sessions": _RUNNING[0],
         "threads": threading.active_count(), "gc_counts": gc.get_count()} | _heap()
    S.log(0, "d85 diag " + json.dumps(d, sort_keys=True))
    return d


def _diag_loop():
    idle_since, had, collected = None, False, False
    while True:
        time.sleep(2)
        try:
            d = _diag()
            if d["running_sessions"]:
                idle_since, had, collected = None, True, False
            elif had and not collected:
                idle_since = idle_since or time.monotonic()
                if time.monotonic() - idle_since >= 4:
                    _diag("before gc")
                    n = gc.collect()
                    S.log(0, f"d85 diag gc collected {n}")
                    after = _diag("after gc")
                    if after["live_sessions"]:       # what still refers to a surviving session
                        for obj in list(_SESSIONS)[:2]:
                            refs = [type(r).__name__ for r in gc.get_referrers(obj)
                                    if not isinstance(r, (weakref.ref, set)) and r is not _SESSIONS]
                            S.log(0, "d85 diag referrers of a session: " + json.dumps(sorted(refs)))
                            del obj
                    collected = True
        except Exception as e:      # observation only
            S.log(0, f"d85 diag failed: {e!r}")


# ------------------------------------------------------------------ point mode

_OWNED = {}             # kind -> WeakSet of session-owned objects
_GC_EVENTS = []         # (t, generation, collected, ms) of collections of generation >= 1
_GC_T0 = [0.0]


def _own(kind, obj):
    if obj is not None:
        try:
            _OWNED.setdefault(kind, weakref.WeakSet()).add(obj)
        except TypeError:       # no weak reference possible: not counted
            pass


def _gc_cb(phase, info):
    if phase == "start":
        _GC_T0[0] = time.perf_counter()
    elif info.get("generation", 0) >= 1 and len(_GC_EVENTS) < 20000:
        _GC_EVENTS.append((round(time.monotonic(), 3), info["generation"], info.get("collected", 0),
                           round((time.perf_counter() - _GC_T0[0]) * 1000, 2)))


def _malloc_totals():
    out = {}
    try:
        libc = ctypes.CDLL(None)
        buf, size = ctypes.c_char_p(), ctypes.c_size_t()
        libc.open_memstream.restype = ctypes.c_void_p
        fp = libc.open_memstream(ctypes.byref(buf), ctypes.byref(size))
        libc.malloc_info(0, ctypes.c_void_p(fp))
        libc.fclose(ctypes.c_void_p(fp))
        xml = ctypes.string_at(buf, size.value).decode("ascii", "replace")
        libc.free(buf)
        tail = xml[xml.rfind("</heap>"):]               # the totals over every arena
        for typ in ("fast", "rest"):
            m = re.search(rf'<total type="{typ}" count="(\d+)" size="(\d+)"', tail)
            if m:
                out[f"free_{typ}_bytes"] = int(m.group(2))
        for typ in ("current", "max"):
            m = re.search(rf'<system type="{typ}" size="(\d+)"', tail)
            if m:
                out[f"system_{typ}"] = int(m.group(1))
        out["arenas"] = len(re.findall(r"<heap nr=", xml))
    except (OSError, AttributeError, ValueError) as e:
        out["error"] = repr(e)
    return out


def _proc_self():
    out = {}
    with open("/proc/self/smaps_rollup") as f:
        for line in f:
            k, _, v = line.partition(":")
            if k in ("Rss", "Anonymous", "Private_Dirty", "Shared_Clean"):
                out[k] = int(v.split()[0]) * 1024
    with open("/proc/self/status") as f:
        for line in f:
            if line.startswith("Threads:"):
                out["os_threads"] = int(line.split()[1])
    return out


def _point(seq, tag, full=False, since=[0.0]):
    import tracemalloc
    d = {"seq": seq, "tag": tag} | _proc_self()
    cur, peak = tracemalloc.get_traced_memory()
    d.update({"py_traced": cur, "py_traced_peak": peak, "tracemalloc_overhead": tracemalloc.get_tracemalloc_memory(),
              "py_blocks": sys.getallocatedblocks(),
              "owned_alive": {k: len(v) for k, v in sorted(_OWNED.items())},
              "py_threads": sorted(t.name.split("-")[0] for t in threading.enumerate()),
              "gc_stats": gc.get_stats(), "gc_count": gc.get_count(),
              "gc_events_since_last": [e for e in _GC_EVENTS if e[0] > since[0]]})
    since[0] = time.monotonic()
    d.update(_heap())
    d.update(_malloc_totals())
    try:
        from PIL import Image
        d["pillow_blocks"] = Image.core.get_stats()
    except Exception as e:
        d["pillow_blocks"] = repr(e)
    if full:
        snap = tracemalloc.take_snapshot()
        try:
            import numpy
            dom = numpy.lib.tracemalloc_domain
        except Exception:
            dom = None
        traces = snap.traces
        d["snapshot_total"] = sum(t.size for t in traces)
        d["snapshot_numpy_domain"] = sum(t.size for t in traces if t.domain == dom) if dom is not None else None
        by_file = {}
        for st in snap.statistics("filename"):
            fn = st.traceback[0].filename
            key = "/".join(Path(fn).parts[-2:])              # no absolute paths in the log
            by_file[key] = by_file.get(key, 0) + st.size
        d["snapshot_top_files"] = sorted(by_file.items(), key=lambda kv: -kv[1])[:15]
        del snap, traces
    S.log(0, "d85 point " + json.dumps(d, sort_keys=True, default=str))


def _points_loop(ctl):
    done = 0
    while True:
        time.sleep(0.2)
        try:
            lines = Path(ctl).read_text().splitlines() if Path(ctl).exists() else []
            for line in lines[done:]:
                seq, _, tag = line.partition(" ")
                if tag == "final-gc":
                    _point(int(seq), "before gc", full=True)
                    n = gc.collect()
                    S.log(0, f"d85 point gc collected {n}")
                    _point(int(seq), "after gc", full=True)
                    ws = _OWNED.get("session")
                    objs = list(ws)[:2] if ws else []
                    here = sys._getframe()
                    for obj in objs:        # what still refers to a surviving session (none expected)
                        refs = [type(r).__name__ for r in gc.get_referrers(obj)
                                if r is not objs and r is not here and r is not ws
                                and not isinstance(r, weakref.ref)]
                        S.log(0, "d85 point referrers of a session: " + json.dumps(sorted(refs)))
                    del objs, here
                    S.log(0, f"d85 point done {seq}")
                else:
                    _point(int(seq), tag, full=tag.endswith(" full"))
                    S.log(0, f"d85 point done {seq}")
                done += 1
        except Exception as e:      # observation only
            S.log(0, f"d85 point failed: {e!r}")
            done += 1


if os.environ.get("D85_DIAG") == "points":
    import tracemalloc
    tracemalloc.start(1)
    gc.callbacks.append(_gc_cb)
    _after_hello_pts = browse.BrowseSession.after_hello

    def after_hello_points(self):
        _after_hello_pts(self)
        _own("session", self)
        w = getattr(self, "worker", None)
        _own("worker", w)
        _own("browser", getattr(w, "browser", None))
        _own("planner", getattr(self, "planner", None))
        _own("strategy", getattr(self, "strategy", None))

    _log_images_pts = S.Session.log_images

    def log_images_points(self, plan):
        _log_images_pts(self, plan)
        _own("page", getattr(self, "last_page", None))

    browse.BrowseSession.after_hello = after_hello_points
    S.Session.log_images = log_images_points
    threading.Thread(target=_points_loop, args=(os.environ["D85_DIAG_CTL"],), daemon=True, name="d85-points").start()

def _cycles_loop(ctl):
    import cyclewalk
    done = 0
    while True:
        time.sleep(0.2)
        try:
            lines = Path(ctl).read_text().splitlines() if Path(ctl).exists() else []
            for line in lines[done:]:
                seq, _, tag = line.partition(" ")
                if tag == "cycles":
                    before = [s["collections"] for s in gc.get_stats()]
                    watch = {k: [weakref.ref(o) for o in ws] for k, ws in _OWNED.items()}
                    t0 = time.perf_counter()
                    rep = cyclewalk.walk(watch)
                    del watch
                    rep["walk_ms"] = round((time.perf_counter() - t0) * 1000)
                    rep["gc_threshold"] = gc.get_threshold()
                    rep["gc_collections_before_walk"] = before
                    rep["gc_collections_after_walk"] = [s["collections"] for s in gc.get_stats()]
                    rep["gc_events_gen1plus"] = _GC_EVENTS[:200]
                    rep["owned_registered_alive"] = {k: len(v) for k, v in sorted(_OWNED.items())}
                    rep["python"] = sys.version.split()[0]
                    S.log(0, "d85 cycles " + json.dumps(rep, sort_keys=True, default=str))
                    del rep
                S.log(0, f"d85 point done {seq}")
                done += 1
        except Exception as e:      # observation only
            S.log(0, f"d85 cycles failed: {e!r}")
            done += 1


if os.environ.get("D85_DIAG") == "cycles":
    # D8.7 stage D (D8-VALIDATION §11.1): session-object cycles found without collecting
    # (tests/cyclewalk.py). No tracemalloc; collections only observed; nothing collects.
    gc.callbacks.append(_gc_cb)
    _after_hello_cyc = browse.BrowseSession.after_hello

    def after_hello_cycles(self):
        _after_hello_cyc(self)
        w = getattr(self, "worker", None)
        b = getattr(w, "browser", None)
        g = getattr(b, "guard", None)
        for kind, obj in (("session", self), ("worker", w), ("browser", b), ("guard", g),
                          ("guard_server", getattr(g, "srv", None)), ("planner", getattr(self, "planner", None)),
                          ("strategy", getattr(self, "strategy", None)), ("pw", getattr(b, "pw", None)),
                          ("pw_browser", getattr(b, "browser", None)), ("pw_context", getattr(b, "context", None))):
            _own(kind, obj)

    _log_images_cyc = S.Session.log_images

    def log_images_cycles(self, plan):
        _log_images_cyc(self, plan)
        _own("page", getattr(self, "last_page", None))
        _own("store", getattr(getattr(self, "worker", None), "store", None))

    browse.BrowseSession.after_hello = after_hello_cycles
    S.Session.log_images = log_images_cycles
    threading.Thread(target=_cycles_loop, args=(os.environ["D85_DIAG_CTL"],), daemon=True,
                     name="d85-cycles").start()

if os.environ.get("D85_DIAG") == "light":
    # D8.7 C2 (D8-VALIDATION §11.2, §11.7): the light observer (tests/obs_light.py). Weak
    # references only; automatic collections observed; no tracemalloc; the single diagnostic
    # collection and the cycle walk only in the final sequence the harness requests.
    import obs_light
    _LIGHT = obs_light.Observer(lambda s: S.log(0, s))
    _LIGHT.gcs.install()

    def _light_emit(kind, rec):
        if kind == "done":
            S.log(0, f"d85 point done {rec}")
        elif kind == "point":
            S.log(0, "d85 light " + json.dumps(rec, sort_keys=True, default=str))
        else:
            S.log(0, "d85 light failed " + json.dumps(rec, sort_keys=True, default=str))

    _run_light = browse.BrowseSession.run

    def run_light(self, *a, **k):
        _LIGHT.reg.started(self.sid)
        _LIGHT.reg.add("session", self.sid, self)
        return _run_light(self, *a, **k)

    _close_light = browse.BrowseSession.close

    def close_light(self):
        try:
            return _close_light(self)
        finally:
            _LIGHT.reg.end(self.sid)        # Chromium closed (or its closing failed): the session has ended

    _after_hello_light = browse.BrowseSession.after_hello

    def after_hello_light(self):
        _after_hello_light(self)
        try:
            w = getattr(self, "worker", None)
            b = getattr(w, "browser", None)
            g = getattr(b, "guard", None)
            for kind, obj in (("worker", w), ("browser", b), ("guard", g), ("guard_server", getattr(g, "srv", None)),
                              ("planner", getattr(self, "planner", None)), ("strategy", getattr(self, "strategy", None)),
                              ("pw", getattr(b, "pw", None)), ("pw_browser", getattr(b, "browser", None)),
                              ("pw_context", getattr(b, "context", None))):
                _LIGHT.reg.add(kind, self.sid, obj)
        except Exception as e:      # observation only
            S.log(self.sid, f"d85 light failed: {e!r}")

    _log_images_light = S.Session.log_images

    def log_images_light(self, plan):
        _log_images_light(self, plan)
        try:
            _LIGHT.reg.add("page", self.sid, getattr(self, "last_page", None))
            _LIGHT.reg.add("store", self.sid, getattr(getattr(self, "worker", None), "store", None))
        except Exception as e:
            S.log(self.sid, f"d85 light failed: {e!r}")

    browse.BrowseSession.run = run_light
    browse.BrowseSession.close = close_light
    browse.BrowseSession.after_hello = after_hello_light
    S.Session.log_images = log_images_light
    threading.Thread(target=obs_light.control_loop, args=(_LIGHT, os.environ["D85_DIAG_CTL"], _light_emit),
                     daemon=True, name="d85-light").start()

if os.environ.get("D85_DIAG") == "1":
    _after_hello_obs = browse.BrowseSession.after_hello

    def after_hello_diag(self):
        _after_hello_obs(self)
        _SESSIONS.add(self)

    browse.BrowseSession.after_hello = after_hello_diag
    _run = browse.BrowseSession.run

    def run_diag(self, *a, **k):
        _RUNNING[0] += 1
        try:
            return _run(self, *a, **k)
        finally:
            _RUNNING[0] -= 1

    browse.BrowseSession.run = run_diag
    threading.Thread(target=_diag_loop, daemon=True, name="d85-diag").start()

if __name__ == "__main__":
    sys.path.append(str(Path(__file__).resolve().parent))
    import ownhome
    ownhome.enter()
    browse.main()
