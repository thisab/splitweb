"""The light observer of the C2 soak (D8.7, D8-VALIDATION §11.2, §11.7): test code only, run in
the browsing server by obs_browse.py with D85_DIAG=light. Never used in C1.

What it holds and does:
- Session-owned objects are named by weak references only (an id -> weak reference table whose
  callback removes the entry and records when the object was freed). No strong reference to a
  session-owned object or a buffer is kept between readings.
- Automatic collections are observed through gc.callbacks: cumulative counters per generation
  and a bounded list of recent events. Thresholds are never changed and nothing collects,
  except the single diagnostic collection of the final sequence.
- No tracemalloc. Python-tracked live memory is therefore not measured; sys.getallocatedblocks()
  (a block count, not bytes) is recorded as an indicator only, and glibc's heap in use is
  reported as what it is: an allocator figure covering Python and native allocations alike.

Readings are taken only when the harness asks (one line per request in the control file).
The final sequence runs in a fixed order, enforced here as well as in the harness:
  "final pre" (all natural-behaviour readings done) -> "cyclewalk <budget MiB>" (at most once)
  -> "final-gc" (the only collection, once).
"""
import collections
import ctypes
import gc
import os
import re
import sys
import threading
import time
import weakref

MAX_EVENTS = 20000          # recent collection events kept (about 1 MiB at most)
MAX_FREED = 4096            # recent session frees kept
WALK_BYTES_PER_OBJECT = 260  # the cycle walk's own memory per tracked object (measured order of magnitude)


class _Mallinfo2(ctypes.Structure):
    _fields_ = [(n, ctypes.c_size_t) for n in ("arena", "ordblks", "smblks", "hblks", "hblkhd", "usmblks",
                                                "fsmblks", "uordblks", "fordblks", "keepcost")]


def allocator():
    """glibc's totals over every arena (mallinfo2) and the arena count (malloc_info)."""
    out = {}
    try:
        libc = ctypes.CDLL(None)
        libc.mallinfo2.restype = _Mallinfo2
        m = libc.mallinfo2()
        out.update({"heap_from_system": m.arena, "heap_in_use": m.uordblks, "heap_free_retained": m.fordblks,
                    "mmapped": m.hblkhd, "top_releasable": m.keepcost})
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


def process():
    out = {}
    try:
        with open("/proc/self/smaps_rollup") as f:
            for line in f:
                k, _, v = line.partition(":")
                if k in ("Rss", "Anonymous", "Private_Dirty", "Private_Clean", "Shared_Clean", "Swap"):
                    out[k] = int(v.split()[0]) * 1024
        with open("/proc/self/status") as f:
            for line in f:
                if line.startswith("Threads:"):
                    out["os_threads"] = int(line.split()[1])
    except (OSError, ValueError) as e:
        out["error"] = repr(e)
    return out


class Registry:
    """Session-owned objects by kind and owning session, through weak references only."""

    def __init__(self, clock=time.monotonic):
        self.clock = clock
        self.lock = threading.Lock()
        self.objs = {}                                  # id -> (weakref, kind, sid)
        self.running = set()                            # sids whose session has not ended
        self.ended = {}                                 # sid -> monotonic time the session ended
        self.freed = collections.Counter()              # kind -> objects freed so far
        self.freed_sessions = collections.deque(maxlen=MAX_FREED)    # (sid, ended at, freed at)
        self.unweakable = collections.Counter()

    def started(self, sid):
        with self.lock:
            self.running.add(sid)

    def end(self, sid):
        with self.lock:
            self.running.discard(sid)
            self.ended[sid] = self.clock()

    def add(self, kind, sid, obj):
        if obj is None:
            return
        key = id(obj)

        def gone(_ref, key=key, kind=kind, sid=sid):       # holds no reference to the object
            with self.lock:
                self.objs.pop(key, None)
                self.freed[kind] += 1
                if kind == "session":
                    self.freed_sessions.append((sid, self.ended.get(sid), self.clock()))
        with self.lock:
            if key in self.objs and self.objs[key][0]() is obj:
                return
            try:
                r = weakref.ref(obj, gone)
            except TypeError:
                self.unweakable[kind] += 1
                return
            self.objs[key] = (r, kind, sid)

    def refs(self, kinds=None):
        """{kind: [weak references]} of the objects still alive (for the cycle walk)."""
        with self.lock:
            out = {}
            for r, kind, _sid in self.objs.values():
                if kinds is None or kind in kinds:
                    out.setdefault(kind, []).append(r)
            return out

    def counts(self, since=None):
        now = self.clock()
        with self.lock:
            live, ended, other = collections.Counter(), collections.Counter(), collections.Counter()
            for _r, kind, sid in self.objs.values():
                (live if sid in self.running else ended if sid in self.ended else other)[kind] += 1
            ended_alive = sorted({sid for _r, kind, sid in self.objs.values()
                                  if kind == "session" and sid in self.ended})
            ages = [now - self.ended[s] for s in ended_alive]
            frees = [(s, e, f) for s, e, f in self.freed_sessions if since is None or f > since]
            delays = sorted(f - e for _s, e, f in frees if e is not None)
            return {"running_sessions": len(self.running), "ended_sessions": len(self.ended),
                    "owned_live_session": dict(live), "owned_ended_session": dict(ended),
                    "owned_unattributed": dict(other),
                    "ended_session_objects_alive": len(ended_alive),
                    "ended_alive_oldest_s": round(max(ages), 1) if ages else None,
                    "sessions_freed_since_last": len(frees),
                    "free_delay_s": ([round(delays[0], 1), round(delays[len(delays) // 2], 1), round(delays[-1], 1)]
                                     if delays else None),
                    "freed_total": dict(self.freed), "unweakable": dict(self.unweakable),
                    "table_entries": len(self.objs)}


class Collections:
    """Automatic collections, observed only (gc.callbacks)."""

    def __init__(self, clock=time.monotonic):
        self.clock = clock
        self.t0 = None
        self.total = collections.Counter()              # generation -> stop events
        self.collected = collections.Counter()
        self.ms = collections.Counter()
        self.events = collections.deque(maxlen=MAX_EVENTS)  # (t, generation, collected, ms)
        self.installed = False

    def cb(self, phase, info):
        if phase == "start":
            self.t0 = time.perf_counter()
            return
        g = info.get("generation", 0)
        ms = (time.perf_counter() - self.t0) * 1000 if self.t0 is not None else 0.0
        self.total[g] += 1
        self.collected[g] += info.get("collected", 0)
        self.ms[g] += ms
        self.events.append((round(self.clock(), 3), g, info.get("collected", 0), round(ms, 2)))

    def install(self):
        if not self.installed:
            gc.callbacks.append(self.cb)
            self.installed = True

    def uninstall(self):
        if self.installed:
            gc.callbacks.remove(self.cb)
            self.installed = False

    def since(self, t):
        ev = [e for e in list(self.events) if t is None or e[0] > t]
        by = collections.Counter(e[1] for e in ev)
        return {"events": dict(by), "collected": sum(e[2] for e in ev),
                "ms_total": round(sum(e[3] for e in ev), 1), "ms_max": max((e[3] for e in ev), default=0.0)}

    def summary(self):
        return {"stop_events": dict(self.total), "collected": dict(self.collected),
                "ms": {g: round(v, 1) for g, v in self.ms.items()}, "kept_events": len(self.events)}


class FinalSequence:
    """pre -> cyclewalk (once, may be skipped) -> gc (once). Anything else is refused."""
    ORDER = ("final pre", "cyclewalk", "final-gc")

    def __init__(self):
        self.done = []

    def allow(self, step):
        if step not in self.ORDER:
            return False, f"unknown final step {step!r}"
        if step in self.done:
            return False, f"{step} already done"
        want = self.ORDER[len(self.done)]
        if step != want:
            return False, f"{step} out of order: {want} is next"
        return True, None

    def mark(self, step):
        ok, why = self.allow(step)
        if not ok:
            raise RuntimeError(why)
        self.done.append(step)


class Observer:
    def __init__(self, log, clock=time.monotonic):
        self.log, self.clock = log, clock
        self.reg = Registry(clock)
        self.gcs = Collections(clock)
        self.final = FinalSequence()
        self.last_point = None
        self.cost_ms = 0.0
        self.points = 0

    def reading(self, seq, tag):
        t = time.perf_counter()
        before_stats = [s["collections"] for s in gc.get_stats()]
        d = {"seq": seq, "tag": tag, "t": round(self.clock(), 3)}
        d["process"] = process()
        d["allocator"] = allocator()
        d["py_blocks_indicator"] = sys.getallocatedblocks()
        d["gc_count"] = gc.get_count()
        d["gc_stats"] = [s["collections"] for s in gc.get_stats()]
        d["gc_since_last"] = self.gcs.since(self.last_point)
        d["gc_total"] = self.gcs.summary()
        d["sessions"] = self.reg.counts(self.last_point)
        names = collections.Counter(th.name.split("-")[0] for th in threading.enumerate())
        d["py_threads"] = dict(names)
        self.last_point = self.clock()
        ms = (time.perf_counter() - t) * 1000
        self.cost_ms += ms
        self.points += 1
        d["observer"] = {"point_ms": round(ms, 2), "total_ms": round(self.cost_ms, 1), "points": self.points,
                         "collections_during_point": [a - b for a, b in
                                                      zip([s["collections"] for s in gc.get_stats()], before_stats)]}
        return d

    def final_step(self, seq, step, arg=None):
        """One step of the final sequence; returns the record to log."""
        self.final.mark(step)
        if step == "final pre":
            return {"final": step, "reading": self.reading(seq, step)}
        if step == "cyclewalk":
            return self._walk(seq, arg)
        return self._collect(seq)

    def _walk(self, seq, budget_mib):
        import cyclewalk
        rec = {"final": "cyclewalk", "budget_mib": budget_mib}
        n = len(gc.get_objects())
        need = n * WALK_BYTES_PER_OBJECT
        rec["tracked_objects"], rec["estimated_walk_mib"] = n, need >> 20
        if budget_mib is None or need > (budget_mib << 20):
            rec["skipped"] = f"estimated {need >> 20} MiB above the {budget_mib} MiB budget"
            rec["after"] = self.reading(seq, "after cyclewalk (skipped)")
            return rec
        enabled = gc.isenabled()
        before = [s["collections"] for s in gc.get_stats()]
        p0 = process()
        t = time.perf_counter()
        watch = self.reg.refs()
        rep = cyclewalk.walk(watch, classify=True)
        del watch
        rec["walk_ms"] = round((time.perf_counter() - t) * 1000)
        rec["report"] = rep
        del rep
        rec["gc_enabled_restored"] = gc.isenabled() == enabled
        rec["collections_during_walk"] = [a - b for a, b in zip([s["collections"] for s in gc.get_stats()], before)]
        p1 = process()
        rec["walk_rss_delta"] = p1.get("Rss", 0) - p0.get("Rss", 0)
        rec["after"] = self.reading(seq, "after cyclewalk")
        return rec

    def _collect(self, seq):
        rec = {"final": "final-gc"}
        t = time.perf_counter()
        rec["collected"] = gc.collect()             # the only collection of the run
        rec["gc_ms"] = round((time.perf_counter() - t) * 1000, 1)
        rec["after"] = self.reading(seq, "after diagnostic gc")
        surv = self.reg.refs()
        ended = {k: v for k, v in rec["after"]["sessions"]["owned_ended_session"].items()}
        rec["surviving_ended_owned"] = ended
        refs = []
        here = sys._getframe()
        for r in surv.get("session", [])[:2]:
            o = r()
            if o is None:
                continue
            refs.append(sorted(type(x).__name__ for x in gc.get_referrers(o)
                               if x is not here and not isinstance(x, weakref.ref)))
            del o
        rec["surviving_session_referrers"] = refs
        del surv, here
        return rec


def control_loop(obs, ctl, emit, poll_s=0.2):
    """Reads "SEQ TAG [ARG]" lines from ctl and answers each with emit(record) then emit done."""
    done = 0
    while True:
        time.sleep(poll_s)
        try:
            lines = []
            if os.path.exists(ctl):
                with open(ctl) as f:
                    lines = f.read().splitlines()
        except OSError:
            continue
        for line in lines[done:]:
            done += 1
            seq_s, _, rest = line.partition(" ")
            try:
                seq = int(seq_s)
                if rest.startswith("cyclewalk"):
                    arg = rest.split()[1] if len(rest.split()) > 1 else None
                    rec = obs.final_step(seq, "cyclewalk", int(arg) if arg else None)
                elif rest in FinalSequence.ORDER:
                    rec = obs.final_step(seq, rest)
                else:
                    rec = obs.reading(seq, rest)
                emit("point", rec)
            except Exception as e:      # observation only: never reaches a session
                emit("failed", {"seq": seq_s, "tag": rest, "error": repr(e)})
            emit("done", seq_s)
