"""Test-only (D8.7 stage D, D8-VALIDATION §11.1): which session-owned objects are cyclic
garbage, and which reference cycles hold them, found without collecting.

The collector's own reachability test is repeated in Python over gc.get_objects():
- an object's references from other tracked objects are subtracted from its reference count;
- an object with references left over is referred to from outside the tracked objects
  (a running frame, a C global, a thread) and is a root;
- everything reachable from a root is live, and the rest is unreachable: cyclic garbage that
  only a collection frees.

Inside the garbage, the strongly connected components with more than one object (or a
self-reference) are the reference cycles. A component that no other garbage refers to is a
retention root. Breaking it frees, by reference counting, everything it alone reaches.

walk() turns automatic collection off for the duration of the walk only, so that the walk's
own allocations cannot set off a collection that would free what it is looking at. It
restores the previous state and never calls gc.collect(). It holds no strong reference to
a watched object when it counts references: watched objects are named by id.

Nothing here is imported by the server. obs_browse.py uses it only with D85_DIAG=cycles.
"""
import gc
import sys
import types
from collections import Counter, deque

MAX_CYCLES_SHOWN = 12
MAX_PATH = 40


def _short_file(fn):
    parts = (fn or "?").replace("\\", "/").split("/")
    return "/".join(parts[-2:])         # never an absolute path in the log


def desc(o):
    if isinstance(o, types.FrameType):
        return f"frame {o.f_code.co_name} ({_short_file(o.f_code.co_filename)}:{o.f_lineno})"
    if isinstance(o, types.FunctionType):
        return f"function {o.__qualname__}"
    if isinstance(o, types.MethodType):
        return f"bound method {getattr(o.__func__, '__qualname__', '?')}"
    if isinstance(o, types.CodeType):
        return f"code {o.co_name}"
    if isinstance(o, types.CellType):
        return "cell"
    if isinstance(o, dict):
        return f"dict[{len(o)}]"
    if isinstance(o, (list, tuple, set, frozenset)):
        return f"{type(o).__name__}[{len(o)}]"
    t = type(o)
    mod = t.__module__ or ""
    return t.__qualname__ if mod == "builtins" else f"{mod}.{t.__qualname__}"


def _key(k):
    r = repr(k)
    return r if len(r) <= 48 else r[:45] + "..."


def label(p, c):
    """The name of the reference from p to c, as far as it can be told."""
    try:
        if isinstance(p, types.FrameType):
            if p.f_back is c:
                return "f_back"
            for k, v in p.f_locals.items():
                if v is c:
                    return f"local {k}"
            return "frame ref"
        if isinstance(p, types.TracebackType):
            return "tb_frame" if p.tb_frame is c else "tb_next" if p.tb_next is c else "tb ref"
        if isinstance(p, BaseException):
            for name in ("__traceback__", "__context__", "__cause__"):
                if getattr(p, name, None) is c:
                    return name
        if isinstance(p, types.CellType):
            return "cell_contents"
        if isinstance(p, types.FunctionType):
            if p.__closure__ and any(cell is c for cell in p.__closure__):
                return "__closure__"
            if p.__defaults__ is c:
                return "__defaults__"
        if isinstance(p, types.MethodType):
            return "__self__" if p.__self__ is c else "__func__"
        if isinstance(p, dict):
            for k, v in p.items():
                if v is c:
                    return f"[{_key(k)}]"
                if k is c:
                    return "key"
        if isinstance(p, (list, tuple)):
            for i, v in enumerate(p):
                if v is c:
                    return f"[{i}]"
        d = getattr(p, "__dict__", None)
        if isinstance(d, dict):
            if d is c:
                return "__dict__"
            for k, v in d.items():
                if v is c:
                    return f".{k}"
        for cls in type(p).__mro__:
            for s in getattr(cls, "__slots__", ()) or ():
                if isinstance(s, str) and getattr(p, s, None) is c:
                    return f".{s}"
    except Exception:
        pass
    return "ref"


def _sccs(nodes, succ):
    """Tarjan, iterative. nodes: iterable of indices; succ(i): successor indices."""
    index, low, on, stack, out = {}, {}, set(), [], []
    n = 0
    for s in nodes:
        if s in index:
            continue
        work = [(s, iter(succ(s)))]
        index[s] = low[s] = n
        n += 1
        stack.append(s)
        on.add(s)
        while work:
            v, it = work[-1]
            advanced = False
            for w in it:
                if w not in index:
                    index[w] = low[w] = n
                    n += 1
                    stack.append(w)
                    on.add(w)
                    work.append((w, iter(succ(w))))
                    advanced = True
                    break
                if w in on:
                    low[v] = min(low[v], index[w])
            if advanced:
                continue
            work.pop()
            if work:
                low[work[-1][0]] = min(low[work[-1][0]], low[v])
            if low[v] == index[v]:
                comp = []
                while True:
                    w = stack.pop()
                    on.discard(w)
                    comp.append(w)
                    if w == v:
                        break
                out.append(comp)
    return out


def cycle_class(members):
    """The D8.7 stage D class of a reference cycle (D8-VALIDATION §11.8), from its members:
    P1 Playwright's per-call stack capture, S1 the network guard and its server, S2 the
    recursive closure of convert.to_page; anything else is "other"."""
    has_guard = has_srv = False
    for o in members:
        if isinstance(o, types.FrameType) and o.f_code.co_name == "capture_library_stack_trace":
            return "P1"
        if isinstance(o, types.FunctionType) and o.__qualname__.endswith("to_page.<locals>.content_state"):
            return "S2"
        t = type(o)
        if t.__name__ == "Guard" and t.__module__.endswith("netguard"):
            has_guard = True
        elif t.__name__ == "_Server" and t.__module__.endswith("netguard"):
            has_srv = True
    return "S1" if has_guard and has_srv else "other"


def walk(watch, classify=False):
    """watch: {kind: [weakly held objects or weakref callables]} -> a JSON-able report.
    The caller must hold no strong reference to a watched object while this runs.
    classify: also the retained garbage by cycle class (cycle_class)."""
    was = gc.isenabled()
    gc.disable()
    try:
        return _walk(watch, classify)
    finally:
        if was:
            gc.enable()


def _walk(watch, classify=False):
    watch_id = {}
    for kind, getters in watch.items():
        for g in getters:
            o = g()
            if o is not None:
                watch_id[id(o)] = kind
            del o
    objs = gc.get_objects()
    pos = {id(o): i for i, o in enumerate(objs)}
    n = len(objs)
    internal = [0] * n
    succ = [None] * n
    leaf_ids = {}                       # untracked referents (bytes, str, arrays): id -> (size, type)
    for i, o in enumerate(objs):
        out = []
        for r in gc.get_referents(o):
            j = pos.get(id(r))
            if j is None:
                if not isinstance(r, (int, float, bool, type(None))):
                    leaf_ids.setdefault(id(r), (sys.getsizeof(r, 0), type(r).__name__))
                continue
            internal[j] += 1
            out.append(j)
        succ[i] = out
    # list element + loop variable + getrefcount's argument = 3
    roots = [i for i, o in enumerate(objs) if sys.getrefcount(o) - 3 - internal[i] > 0]
    live = bytearray(n)
    parent = {}
    dq = deque(roots)
    for i in roots:
        live[i] = 1
    while dq:
        i = dq.popleft()
        for j in succ[i]:
            if not live[j]:
                live[j] = 1
                parent[j] = i
                dq.append(j)
    garbage = [i for i in range(n) if not live[i]]
    gset = set(garbage)
    gsucc = lambda i: [j for j in succ[i] if j in gset]  # noqa: E731

    rep = {"tracked": n, "roots": len(roots), "live": n - len(garbage), "garbage": len(garbage)}
    watched = {}
    reachable_paths = []
    for oid, kind in watch_id.items():
        i = pos.get(oid)
        st = "untracked" if i is None else ("garbage" if i in gset else "live")
        watched.setdefault(kind, Counter())[st] += 1
        if st == "live" and len(reachable_paths) < 4:
            path, k = [], i
            while k in parent and len(path) < MAX_PATH:
                path.append(desc(objs[k]))
                k = parent[k]
            path.append(desc(objs[k]) + " (root)")
            reachable_paths.append({"kind": kind, "from_root": path[::-1]})
    rep["watched"] = {k: dict(v) for k, v in watched.items()}
    rep["watched_live_paths"] = reachable_paths

    comps = _sccs(garbage, gsucc)
    comp_of = {}
    for ci, comp in enumerate(comps):
        for v in comp:
            comp_of[v] = ci
    cyclic = [ci for ci, comp in enumerate(comps)
              if len(comp) > 1 or comps[ci][0] in succ[comps[ci][0]]]
    has_pred = set()
    for v in garbage:
        for w in gsucc(v):
            if comp_of[w] != comp_of[v]:
                has_pred.add(comp_of[w])
    sources = [ci for ci in cyclic if ci not in has_pred]

    def reach(ci):
        seen, dq2 = set(comps[ci]), deque(comps[ci])
        while dq2:
            v = dq2.popleft()
            for w in gsucc(v):
                if w not in seen:
                    seen.add(w)
                    dq2.append(w)
        return seen

    def nbytes(members):
        total, lids = 0, set()
        for v in members:
            total += sys.getsizeof(objs[v], 0)
            for r in gc.get_referents(objs[v]):
                if id(r) in leaf_ids and id(r) not in lids:
                    lids.add(id(r))
                    total += leaf_ids[id(r)][0]
        return total

    def cycle_through(start, comp):
        cset, prev, dq3 = set(comp), {}, deque([start])
        while dq3:
            v = dq3.popleft()
            for w in gsucc(v):
                if w not in cset:
                    continue
                if w == start:
                    path, k = [start], v
                    chain = []
                    while k != start:
                        chain.append(k)
                        k = prev[k]
                    path += chain[::-1] + [start]
                    return [f"{desc(objs[a])} --{label(objs[a], objs[b])}-->" for a, b in zip(path, path[1:])] \
                        + [desc(objs[start])]
                if w not in prev:
                    prev[w] = v
                    dq3.append(w)
        return None

    # the cycles that contain watched objects, and the retention roots
    cand = []
    for ci in cyclic:
        comp = comps[ci]
        kinds = Counter(watch_id[id(objs[v])] for v in comp if id(objs[v]) in watch_id)
        if not kinds and ci not in sources:
            continue
        r = reach(ci)
        rk = Counter(watch_id[id(objs[v])] for v in r if id(objs[v]) in watch_id)
        cand.append((not rk, -nbytes(r), ci, kinds, rk, r))
    cand.sort(key=lambda t: t[:2])
    cyc = []
    for _, negb, ci, kinds, rk, r in cand[:MAX_CYCLES_SHOWN]:
        comp = comps[ci]
        start = next((v for v in comp if id(objs[v]) in watch_id), None)
        if start is None:
            start = next((v for v in comp if isinstance(objs[v], types.FrameType)), comp[0])
        cyc.append({"size": len(comp), "retention_root": ci in sources,
                    "watched_in_cycle": dict(kinds), "watched_reached": dict(rk),
                    "types": Counter(desc(objs[v]).split(" (")[0] for v in comp).most_common(10),
                    "reaches_objects": len(r), "reaches_bytes": -negb,
                    "cycle": cycle_through(start, comp)})
    rep["cyclic_components"] = len(cyclic)
    rep["retention_roots"] = len(sources)
    rep["roots_reaching_watched"] = sum(1 for t in cand if t[4] and t[2] in sources)
    rep["cycles"] = cyc
    del cand

    # for each watched object outside every cycle: the path from the nearest cycle to it
    pred = {}
    for v in garbage:
        for w in gsucc(v):
            pred.setdefault(w, []).append(v)
    in_cycle = {v for ci in cyclic for v in comps[ci]}
    held = []
    for oid, kind in watch_id.items():
        i = pos.get(oid)
        if i is None or i not in gset or i in in_cycle:
            continue
        prev, dq4, hit = {i: None}, deque([i]), None
        while dq4 and hit is None:
            v = dq4.popleft()
            for u in pred.get(v, ()):
                if u not in prev:
                    prev[u] = v
                    if u in in_cycle:
                        hit = u
                        break
                    dq4.append(u)
        if hit is None:
            held.append({"kind": kind, "path": None})
            continue
        path, k = [], hit
        while k is not None:
            path.append(k)
            k = prev[k]
        held.append({"kind": kind, "path": [f"{desc(objs[a])} --{label(objs[a], objs[b])}-->"
                                            for a, b in zip(path, path[1:])] + [desc(objs[path[-1]])]})
    rep["held_from_cycle"] = held
    del pred, in_cycle

    if classify:
        # per class: its cycles, everything they reach, and what they alone reach (what
        # breaking every cycle of that class would free without a collection)
        cls = {}
        for ci in cyclic:
            cls.setdefault(cycle_class([objs[v] for v in comps[ci]]), []).append(ci)
        reach_of = {}
        for name, cis in cls.items():
            seen, dq5 = set(), deque()
            for ci in cis:
                for v in comps[ci]:
                    if v not in seen:
                        seen.add(v)
                        dq5.append(v)
            while dq5:
                v = dq5.popleft()
                for w in gsucc(v):
                    if w not in seen:
                        seen.add(w)
                        dq5.append(w)
            reach_of[name] = seen
        by = {}
        for name, cis in cls.items():
            others = set()
            for o2, r2 in reach_of.items():
                if o2 != name:
                    others |= r2
            only = reach_of[name] - others
            wk = Counter(watch_id[id(objs[v])] for v in reach_of[name] if id(objs[v]) in watch_id)
            wo = Counter(watch_id[id(objs[v])] for v in only if id(objs[v]) in watch_id)
            by[name] = {"cycles": len(cis), "cycle_objects": sum(len(comps[ci]) for ci in cis),
                        "reaches_objects": len(reach_of[name]), "reaches_bytes": nbytes(reach_of[name]),
                        "only_objects": len(only), "only_bytes": nbytes(only),
                        "watched_reached": dict(wk), "watched_only": dict(wo)}
            del others, only
        rep["by_class"] = by
        del reach_of, cls

    # the garbage as a whole
    by_type, frames, tasks, excs = Counter(), Counter(), 0, Counter()
    for v in garbage:
        o = objs[v]
        by_type[type(o).__name__] += sys.getsizeof(o, 0)
        if isinstance(o, types.FrameType):
            frames[f"{o.f_code.co_name} ({_short_file(o.f_code.co_filename)})"] += 1
        elif isinstance(o, BaseException):
            excs[type(o).__name__] += 1
        elif type(o).__name__ == "Task":
            tasks += 1
    lids = set()
    for v in garbage:
        for r in gc.get_referents(objs[v]):
            if id(r) in leaf_ids and id(r) not in lids:
                lids.add(id(r))
                by_type["leaf " + leaf_ids[id(r)][1]] += leaf_ids[id(r)][0]
    rep["garbage_bytes_by_type"] = by_type.most_common(14)
    rep["garbage_bytes"] = sum(by_type.values())
    rep["garbage_frames"] = frames.most_common(25)
    rep["garbage_exceptions"] = excs.most_common(10)
    rep["garbage_tasks"] = tasks
    big = []
    for v in garbage:
        for r in gc.get_referents(objs[v]):
            if id(r) in leaf_ids and leaf_ids[id(r)][0] >= 256 * 1024:
                big.append((leaf_ids[id(r)][0], leaf_ids[id(r)][1], desc(objs[v]), label(objs[v], r)))
    big.sort(reverse=True)
    rep["largest_leaves"] = big[:15]
    del objs, pos, succ, internal, parent, garbage, gset, comps, comp_of, leaf_ids
    return rep
