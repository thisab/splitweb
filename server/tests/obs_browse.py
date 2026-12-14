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
    browse.main()
