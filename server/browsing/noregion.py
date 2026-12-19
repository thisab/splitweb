"""Drawn pictures that no region covers, and why (D-227; log only, no behaviour).

The client never sends a click that falls outside every region (PROTOCOL.md 10.12), so a picture
that the page makes clickable only through its own scripts (no link, form control, ARIA role or
cursor: pointer) cannot be clicked: nothing reaches the server and nothing is logged. This
diagnostic says how often that happens and what those pictures have, in two parts:

- static(), during the conversion, from the snapshot: the drawn pictures (images, SVG, canvas,
  video, CSS backgrounds, small masked icons) of at least MIN_SIDE px a side whose centre lies in
  no region, with the region geometry around them (the share of the picture that regions cover, the
  regions inside it), their clipping and place against the viewport, and one reason from WHY. The
  reason comes from the element and its ancestors (at most DEPTH): a state that forbids a region
  (pointer-events: none, inert, aria-disabled, disabled), a kind whose region lies elsewhere
  (clipped, covered or over the cap), a role without an action, a tabindex or an inline handler
  attribute alone, or nothing at all;
- live(), after the page was sent, through CDP, for the LIVE_MAX largest: the browser's own hit
  test at the picture's centre (the element itself, something inside it, an ancestor or another
  element over it), and the event listeners of the element, its ancestors (at most CHAIN_MAX),
  the document and the window, for click, mouse button, pointer button and touch events
  (DOMDebugger.getEventListeners on the page's own objects: a listener on an ancestor, the
  document or the window can delegate clicks to the picture). Read only: no page script runs, the
  page is not scrolled, nothing is dispatched. Bounded by LIVE_BUDGET_S and LIVE_CALLS_MAX.

Nothing here logs text, URLs, values, ids, classes or script locations: counts, reasons from
fixed sets, element names, roles and cursor keywords as bounded tokens, sizes and positions."""
import re
import time

KINDS = ("img", "svg", "canvas", "video", "background", "mask")
MIN_SIDE = 12                   # px: smaller pictures are not counted
BITMAPS_MAX = 512               # pictures examined per conversion
DEPTH = 8                       # ancestors read for the static reason
DESCRIBE_MAX = 8                # pictures described in the log line
LIVE_MAX = 12                   # pictures examined live, largest first
CHAIN_MAX = 32                  # ancestors whose listeners are read
LIVE_BUDGET_S = 0.25            # the live part, at most
LIVE_CALLS_MAX = 160            # CDP calls of the live part, at most
LIVE_RUNS_PER_LOAD = 3          # live parts per page load (a new set of pictures each)
GROUP = "splitweb-noregion"

WHY = ("pointer-events", "inert", "aria-disabled", "disabled", "region elsewhere", "role without action",
       "tabindex only", "inline handler only", "no signal")
HANDLER_ATTRS = {"onclick": "click", "ondblclick": "click", "onauxclick": "click",
                 "onmousedown": "mouse", "onmouseup": "mouse", "onpointerdown": "pointer",
                 "onpointerup": "pointer", "ontouchstart": "touch", "ontouchend": "touch"}
EVENTS = {"click": "click", "dblclick": "click", "auxclick": "click", "mousedown": "mouse", "mouseup": "mouse",
          "pointerdown": "pointer", "pointerup": "pointer", "touchstart": "touch", "touchend": "touch"}
CLASSES = ("click", "mouse", "pointer", "touch")
WHERE = ("self", "parent", "ancestor 2-3", "ancestor 4-8", "ancestor 9+", "document", "window", "none",
         "not read")
HIT = ("self", "inside", "ancestor", "other", "outside the viewport", "gone", "not read")
CONTROLS = frozenset(("BUTTON", "INPUT", "SELECT", "TEXTAREA", "FIELDSET"))
_TOKEN = re.compile(r"[a-z][a-z0-9-]{0,23}")


def token(s):
    s = (s or "").lower()
    return s if _TOKEN.fullmatch(s) else "?"


def _area(r):
    return max(0.0, r[2]) * max(0.0, r[3])


def _inter(a, b):
    x0, y0 = max(a[0], b[0]), max(a[1], b[1])
    x1, y1 = min(a[0] + a[2], b[0] + b[2]), min(a[1] + a[3], b[1] + b[3])
    return (x0, y0, x1 - x0, y1 - y0) if x1 > x0 and y1 > y0 else None


def _inside(p, r):
    return r[0] <= p[0] < r[0] + r[2] and r[1] <= p[1] < r[1] + r[3]


def where_of(depth):
    """WHERE bucket of an ancestor depth (0: the element itself)."""
    return ("self" if depth == 0 else "parent" if depth == 1 else "ancestor 2-3" if depth <= 3
            else "ancestor 4-8" if depth <= 8 else "ancestor 9+")


def static(drawn, regions, g):
    """The static part. drawn: [(kind, node, (x, y, w, h) box, clip or None)] of the pictures drawn;
    regions: [(x, y, w, h)] of the regions sent (document px, as the boxes); g: the snapshot's
    accessors (names, parent, attr(n, name), style(n) -> [values] or None, S, kind(n) -> the
    interactive kind or None, link(n) -> the node of its link or -1, role(n) -> an ARIA role or None,
    bids, vp (x, y, w, h)). Returns the statistics, with "live": the pictures for live()."""
    t0 = time.perf_counter()
    out = {"pictures": 0, "without": 0, "kinds": {}, "why": {}, "signals": {}, "clipped": 0, "outside": 0,
           "partly": 0, "regions_inside": 0, "over_cap": 0, "described": [], "live": []}
    names, parent, attr, S = g.names, g.parent, g.attr, g.S

    def count(d, k):
        d[k] = d.get(k, 0) + 1

    def sv(n, prop):
        v = g.style(n)
        return v[S[prop]] if v is not None and len(v) > S[prop] else ""
    found, seen = [], set()
    for kind, n, box, clip in drawn:
        if kind not in KINDS or n is None or n in seen:
            continue
        seen.add(n)
        vis = _inter(box, clip) if clip is not None else box
        if vis is None or vis[2] < MIN_SIDE or vis[3] < MIN_SIDE:
            continue
        if out["pictures"] >= BITMAPS_MAX:
            out["over_cap"] += 1
            continue
        out["pictures"] += 1
        c = (vis[0] + vis[2] / 2, vis[1] + vis[3] / 2)
        if any(_inside(c, r) for r in regions):
            continue
        found.append((kind, n, box, vis))
    found.sort(key=lambda f: -_area(f[3]))
    for kind, n, box, vis in found:
        out["without"] += 1
        count(out["kinds"], kind)
        covered = sum(_area(i) for i in (_inter(vis, r) for r in regions) if i is not None)
        share = min(1.0, covered / max(1.0, _area(vis)))
        inside = sum(1 for r in regions if r[0] >= vis[0] and r[1] >= vis[1]
                     and r[0] + r[2] <= vis[0] + vis[2] and r[1] + r[3] <= vis[1] + vis[3])
        out["partly"] += 1 if share > 0 else 0
        out["regions_inside"] += inside
        clipped = _area(vis) < 0.9 * _area(box)
        outside = g.vp[2] > 0 and _inter(vis, g.vp) is None
        out["clipped"] += clipped
        out["outside"] += outside
        # the element and its ancestors: what forbids a region, and what would have made one
        chain, k = [], n
        while 0 <= k < len(names) and names[k] != "#document" and len(chain) < CHAIN_MAX + 1:
            chain.append(k)
            k = parent[k] if k < len(parent) else -1
        why, sig, handlers = None, set(), set()
        for depth, k in enumerate(chain[:DEPTH + 1]):
            if names[k] in ("BODY", "HTML"):
                break
            if depth == 0 and sv(k, "pointer-events") == "none":
                why = why or "pointer-events"
            if attr(k, "inert") is not None:
                why = why or "inert"
            if (attr(k, "aria-disabled") or "").strip().lower() == "true":
                why = why or "aria-disabled"
            if names[k] in CONTROLS and attr(k, "disabled") is not None:
                why = why or "disabled"
            if g.kind(k) is not None or g.link(k) >= 0:
                sig.add("kind")
            if g.role(k) is not None:
                sig.add("role")
            if attr(k, "tabindex") is not None:
                sig.add("tabindex")
            if sv(k, "cursor") == "pointer":
                sig.add("cursor")
            for a, cls in HANDLER_ATTRS.items():
                if attr(k, a) is not None:
                    handlers.add(cls)
        if handlers:
            sig.add("handler attribute")
        why = why or ("region elsewhere" if "kind" in sig else "role without action" if "role" in sig
                      else "tabindex only" if "tabindex" in sig else "inline handler only" if handlers
                      else "no signal")
        count(out["why"], why)
        for s_ in sig:
            count(out["signals"], s_)
        d = {"kind": kind, "tag": token(names[n]), "role": token(g.role(n)) if g.role(n) else "",
             "cursor": token(sv(n, "cursor")) if sv(n, "cursor") else "", "box": tuple(round(v) for v in vis),
             "share": round(share * 100), "inside": inside, "clipped": clipped, "outside": outside, "why": why,
             "chain": [g.bids[k] for k in chain if k < len(g.bids)]}
        if len(out["described"]) < DESCRIBE_MAX:
            out["described"].append(d)
        if len(out["live"]) < LIVE_MAX:
            out["live"].append(d)
    doc = next((k for k in range(min(len(names), len(g.bids))) if names[k] == "#document"), -1)
    out["document"] = g.bids[doc] if doc >= 0 else None
    out["ms"] = round((time.perf_counter() - t0) * 1000, 1)
    return out


# Read in the capture's isolated world (world.World): where the element is now, and what the
# browser's hit test finds at its centre. Element names only.
HIT_JS = r"""function (el, a) {
  if (!el || !el.isConnected) return {hit: 'gone'};
  const r = el.getBoundingClientRect();
  const vw = document.documentElement.clientWidth, vh = document.documentElement.clientHeight;
  const x0 = Math.max(0, r.left), y0 = Math.max(0, r.top);
  const x1 = Math.min(vw, r.right), y1 = Math.min(vh, r.bottom);
  if (x1 - x0 < 1 || y1 - y0 < 1) return {hit: 'outside the viewport'};
  const t = document.elementFromPoint((x0 + x1) / 2, (y0 + y1) / 2);
  const up = (n) => n.nodeType === 11 ? n.host : (n.parentNode || null);
  function contains(o, n) { for (; n; n = up(n)) if (n === o) return true; return false; }
  let hit = 'other';
  if (t === el) hit = 'self';
  else if (t && contains(el, t)) hit = 'inside';
  else if (t && contains(t, el)) hit = 'ancestor';
  const cs = t ? getComputedStyle(t) : null;
  return {hit, tag: t ? String(t.localName || '') : '', cursor: cs ? cs.cursor : '',
          op: cs ? Number(cs.opacity) : 1, w: Math.round(r.width), h: Math.round(r.height)};
}"""


def live(cdp, world, st):
    """The live part for the pictures static() kept: {"checked", "hit", "where", "classes", "described",
    "calls", "ms", "over_budget"}. world: the main frame's world.World."""
    t0 = time.monotonic()
    calls = [0]
    res = {"checked": 0, "hit": {}, "where": {}, "classes": {}, "described": [], "calls": 0, "ms": 0,
           "over_budget": 0}

    def count(d, k):
        d[k] = d.get(k, 0) + 1

    def budget():
        return time.monotonic() - t0 < LIVE_BUDGET_S and calls[0] < LIVE_CALLS_MAX

    def send(method, params):
        calls[0] += 1
        return cdp.send(method, params)
    memo = {}       # backendNodeId or "window" -> {class: True} of its listeners, or None (not read)

    def listeners(key):
        if key in memo:
            return memo[key]
        if not budget():
            return None
        got = None
        try:
            if key == "window":
                oid = send("Runtime.evaluate", {"expression": "this", "objectGroup": GROUP})["result"].get("objectId")
            else:
                oid = send("DOM.resolveNode", {"backendNodeId": key, "objectGroup": GROUP})["object"].get("objectId")
            if oid and budget():
                ls = send("DOMDebugger.getEventListeners", {"objectId": oid}).get("listeners", [])
                got = {EVENTS[x.get("type")] for x in ls if x.get("type") in EVENTS}
        except Exception:
            got = None
        memo[key] = got
        return got
    try:
        for d in st.get("live", ()):
            if not budget():
                res["over_budget"] += 1
                continue
            res["checked"] += 1
            hit = {"hit": "not read"}
            oid = world.resolve(d["chain"][0], GROUP) if d["chain"] else None
            calls[0] += 1
            if oid is None:
                hit = {"hit": "gone"}
            else:
                try:
                    calls[0] += 1
                    h = world.call_on(HIT_JS, oid, None, GROUP)
                    if isinstance(h, dict) and h.get("hit") in HIT:
                        hit = h
                except Exception:
                    pass
            count(res["hit"], hit["hit"])
            near, classes = "none", {}
            keys = [(where_of(i), b) for i, b in enumerate(d["chain"][:CHAIN_MAX + 1])]
            keys += [("document", st.get("document")), ("window", "window")]
            for where, key in keys:
                if key is None:
                    continue
                got = listeners(key)
                if got is None:
                    near = "not read" if near == "none" else near
                    break
                for c in got:
                    classes.setdefault(c, where)
                if got and near in ("none",):
                    near = where
            count(res["where"], near)
            for c in classes:
                count(res["classes"], c)
            if len(res["described"]) < DESCRIBE_MAX:
                res["described"].append({"tag": d["tag"], "size": d["box"][2:], "hit": hit["hit"], "over": token(hit.get("tag")) if hit["hit"] == "other" else "",
                                         "near": near, "classes": {c: classes[c] for c in CLASSES if c in classes}})
    finally:
        world.release(GROUP)
    res["calls"] = calls[0]
    res["ms"] = int((time.monotonic() - t0) * 1000)
    return res


def note(st):
    """The log line of the static part, or ""."""
    if not st or not st.get("pictures"):
        return ""
    ds = []
    for d in st["described"]:
        s = d["tag"] + (f" role={d['role']}" if d["role"] else "") + (f" cursor={d['cursor']}" if d["cursor"] else "")
        s += f" {d['kind']} {d['box'][2]}x{d['box'][3]}@{d['box'][0]},{d['box'][1]}"
        s += f", regions over {d['share']}%" + (f" ({d['inside']} inside)" if d["inside"] else "")
        s += ", clipped" if d["clipped"] else ""
        s += ", outside the viewport" if d["outside"] else ""
        ds.append(f"{s}: {d['why']}")
    return (f"no region (D-227): {st['without']} of {st['pictures']} pictures without a region at their centre "
            f"{dict(sorted(st['kinds'].items()))}, why {dict(sorted(st['why'].items()))}, signals "
            f"{dict(sorted(st['signals'].items()))}, {st['partly']} partly under regions "
            f"({st['regions_inside']} regions inside them), {st['clipped']} clipped, {st['outside']} outside the "
            f"viewport" + (f", {st['over_cap']} over the cap" if st["over_cap"] else "") + f", {st['ms']} ms"
            + ("; " + "; ".join(ds) if ds else ""))


def live_note(res):
    """The log line of the live part."""
    ds = []
    for d in res["described"]:
        s = f"{d['tag']} {d['size'][0]}x{d['size'][1]}: hit {d['hit']}" + (f" ({d['over']})" if d["over"] else "") + f", nearest listener {d['near']}"
        if d["classes"]:
            s += " " + ", ".join(f"{c}@{w}" for c, w in d["classes"].items())
        ds.append(s)
    return (f"no region, live (D-227): {res['checked']} pictures checked in {res['ms']} ms, {res['calls']} CDP "
            f"calls" + (f", {res['over_budget']} left over the budget" if res["over_budget"] else "")
            + f"; hit at the centre {dict(sorted(res['hit'].items()))}; nearest listener "
            f"{dict(sorted(res['where'].items()))}; with listeners {dict(sorted(res['classes'].items()))}"
            + ("; " + "; ".join(ds) if ds else ""))
