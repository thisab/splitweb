"""Interaction in the live page (PROTOCOL.md 10.12 steps 4 to 6 and 10.13, D-194), on the
worker thread: the checks against the live page and the actual hit target, the dispatch of a
click or of entered text, and the completion (navigation, settling, refresh).

Every script runs in the capture's isolated world (world.World): the page cannot redefine
what the checks read. The order of 10.12 step 4 is kept: page load, element, state, then
for a click the scroll restored and read back and the browser's own hit test, with nothing
in between but the expiry check, immediately before the dispatch.

Entered text and field values are never logged: only lengths, seq, target_node and outcomes.
"""
import time
from urllib.parse import urldefrag

from .frames import FRAME_CHECK_JS, LIB as FRAME_LIB, SCAN_NODES_MAX, frame_loader
from .world import World

# outcomes and flags (10.11)
NO_CHANGE, REFRESHED, NAVIGATED, STALE, REFUSED, SUPERSEDED, FAILED = range(7)
OUTCOME_NAMES = ("NO_CHANGE", "REFRESHED", "NAVIGATED", "STALE", "REFUSED", "SUPERSEDED", "FAILED")
NOT_SUBMITTED = 1
DISPATCH_MAX_S = 10.0           # 10.12 Deadlines: the dispatch begins at most this long after receipt
RESULT_MAX_S = 60.0             # ... and the result is sent at most this long after it
SETTLE_QUIET_MS = 500           # step 6: no layout or DOM change for this long ...
SETTLE_MAX_MS = 5000            # ... at most this long
NAV_COMMIT_S = 20.0             # a navigation that has not replaced the document after this ...
NAV_GRACE_S = 0.5               # ... or this long after its requests ended, did not (download, 204)
NETWORK_IDLE_MS = 3000          # after a navigation's load event, as a load (worker.SETTLE_MAX_MS)
POPUP_URL_S = 3.0               # a page the click opened: its address, at most this long
SCROLL_QUIET_MS = 300           # step 4 (D-200): after the click's scroll, two frames, then no layout
SCROLL_SETTLE_MAX_MS = 1000     # ... or DOM change for this long, at most this long in all
SCROLL_WAIT_SLACK_MS = 250      # measured by the server: a longer wait (a busy page) is STALE
GROUP = "splitweb-interact"
# D-207: what a CDP call says when the document its execution context belonged to is gone
LOST_CONTEXT = ("cannot find context with specified id", "execution context was destroyed",
                "inspected target navigated or closed")

# The checks of 10.12 step 4 (op "click", "text"), 5.2 (op "focused") and 5.4 (op "enter":
# SUBMIT is allowed for a multi-line field too when the text has no line break, D-200),
# in one call. a: {op, kind, multiline, line_break, submit, vkey, x, y, sx, sy, layer, phase}.
# A click is checked twice (D-200): phase "scroll" checks the element and restores the scroll
# (returning how far it moved); after the page's reaction to it, phase "hit" checks everything
# again and runs the hit test; on failure it describes what was found (names and boxes only).
INTERACT_JS = r"""function (el, a) {""" + FRAME_LIB + r"""
  const TEXTY = ['text', 'search', 'email', 'url', 'tel', 'number', 'password'];
  const BUTTONS = ['submit', 'button', 'reset', 'image'];
  const HTML = 'http://www.w3.org/1999/xhtml';
  const FRAME_HOSTS = ['iframe', 'frame', 'object', 'embed'];
  const no = (r, why) => ({r, why});
  function kindOf(e, cs) {
    const n = e.localName, h = e.namespaceURI === HTML;
    if (h && FRAME_HOSTS.includes(n)) return 0;   // never a region: a click would act inside the frame (D-212)
    if (h && n === 'input') {
      const t = e.type;
      return TEXTY.includes(t) ? 3 : (t === 'checkbox' || t === 'radio') ? 4 : BUTTONS.includes(t) ? 2 : 0;
    }
    if (h && n === 'textarea') return 3;
    if (h && n === 'a' && e.hasAttribute('href')) return 1;
    if (h && (n === 'button' || n === 'summary')) return 2;
    const rk = roleKind(e);                       // D-195, D-215 (browsing/roles.py)
    if (rk) return rk[0];
    return cs.cursor === 'pointer' ? 2 : 0;
  }
  function crc(s) {
    let t = crc.t;
    if (!t) {
      t = crc.t = [];
      for (let n = 0; n < 256; n++) {
        let c = n;
        for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
        t[n] = c >>> 0;
      }
    }
    let r = 0xFFFFFFFF;
    for (let i = 0; i < s.length; i++) {
      const u = s.charCodeAt(i);
      r = t[(r ^ u) & 0xFF] ^ (r >>> 8);
      r = t[(r ^ (u >>> 8)) & 0xFF] ^ (r >>> 8);
    }
    return (r ^ 0xFFFFFFFF) >>> 0;
  }
  function focused() {
    let f = document.activeElement;
    while (f && f.shadowRoot && f.shadowRoot.activeElement) f = f.shadowRoot.activeElement;
    return f === el;
  }
  if (!el || !el.isConnected) return no('stale', 'the element is gone');
  const cs = getComputedStyle(el);
  if (el.getClientRects().length === 0 || cs.visibility !== 'visible') return no('stale', 'the element is not rendered');
  const multi = el.localName === 'textarea';
  if (a.op === 'enter') {
    if (!focused()) return no('stale', 'the field lost the focus');
    if (multi !== a.multiline) return no('stale', 'the field changed between single- and multi-line');
    if (!multi && (el.localName !== 'input' || !TEXTY.includes(el.type))) return no('stale', 'not a text field');
    if (el.matches(':disabled') || el.readOnly) return no('stale', 'the field is disabled or read-only');
    if (el.type === 'password') return no('stale', 'the field is a password field');
    return {r: 'ok'};
  }
  if (a.op !== 'owner' && kindOf(el, cs) !== a.kind) return no('stale', 'the element is of another kind');
  if (a.op !== 'owner' && el.matches(':disabled')) return no('refused', 'the element is disabled');
  if (a.op === 'click' && a.kind === 4 && byRole(el) && ariaTrue(el, 'aria-disabled'))
    return no('refused', 'the element is disabled (aria-disabled)');
  if (a.op !== 'click' && a.op !== 'owner') {
    if (el.readOnly) return no('refused', 'the field is read-only');
    if (el.type === 'password') return no('refused', 'the field is a password field');
    if (a.line_break && !multi) return no('refused', 'a line break for a single-line field');
    if (a.submit && a.line_break) return no('refused', 'SUBMIT with a line break in the text');
    if (multi !== a.multiline) return no('stale', 'the field changed between single- and multi-line');
    const v = el.value;
    if (!a.vkey || v.length !== a.vkey[0] || crc(v) !== a.vkey[1]) return no('stale', 'the field\'s value changed');
    if (a.op === 'focused' && !focused()) return no('stale', 'the field did not receive the focus');
    return {r: 'ok', length: v.length};
  }
  const bx = scrollX, by = scrollY;
  scrollTo({left: a.sx, top: a.sy, behavior: 'instant'});     // instantaneous whatever scroll-behavior the page sets
  const ax = scrollX, ay = scrollY;
  if (Math.abs(ax - a.sx) > 1 || Math.abs(ay - a.sy) > 1) return no('stale', 'the scroll position was not reached');
  const moved = Math.round(Math.max(Math.abs(ax - bx), Math.abs(ay - by)));
  if (a.phase === 'scroll') return {r: 'ok', moved};
  // the hit test follows a scroll that changed nothing: else the page scrolled by itself, and
  // its handlers would run between the hit test and the dispatch
  if ((a.phase === 'hit' || a.phase === 'state') && moved > 1) return no('stale', 'the page scrolled by itself during the checks');
  let vx = a.x - ax, vy = a.y - ay;
  const L = a.layer;
  if (L && L.mode === 1) { vx = a.x; vy = a.y; }
  if (L && L.mode === 2) {
    const sy = Math.round(ay), B = Math.round(L.y), H = Math.round(L.y + L.h) - B;
    const shift = Math.min(Math.max(sy + Math.round(L.top) - B, 0), Math.max(0, Math.round(L.limit) - (B + H)));
    vy = a.y - ay + shift;
  }
  if (!(vx >= 0 && vy >= 0 && vx < innerWidth && vy < innerHeight)) return no('stale', 'the point is outside the viewport');
  if (a.op === 'owner') {
    // D-214: the main document's frame element of a target inside a frame, where the document had
    // it (a.box: its content box, page px), as it was seen; the point inside its content box
    if (!isOwner(el)) return no('stale', 'not a frame element');
    const e = effects(el);
    if (e) return no('stale', 'the frame element is altered (' + e + ')');
    const cb = contentBox(el);
    const pb = [cb[0] + ax, cb[1] + ay, cb[2], cb[3]];
    for (let i = 0; i < 4; i++) if (Math.abs(pb[i] - a.box[i]) > 1) return no('stale', 'the frame element moved or was resized');
    const cx = vx - cb[0], cy = vy - cb[1];
    if (!(cx >= 0 && cy >= 0 && cx < cb[2] && cy < cb[3])) return no('stale', 'the point is not inside the frame');
    if (a.phase !== 'hit') return {r: 'ok', moved, vx, vy, cx, cy};
    const hf = hitAt(vx, vy);
    if (hf !== el) return no('stale', 'another element is at the point over the frame (' + (hf ? hf.localName : 'nothing') + ')');
    return {r: 'ok', vx, vy, cx, cy};
  }
  let h = document.elementFromPoint(vx, vy);
  while (h && h.shadowRoot) {
    const i = h.shadowRoot.elementFromPoint(vx, vy);
    if (!i || i === h) break;
    h = i;
  }
  const up = (n) => n.nodeType === 11 ? n.host : (n.parentNode || null);
  if (h && h !== el && h.namespaceURI === HTML && FRAME_HOSTS.includes(h.localName))
    return no('stale', 'a frame is at the point (' + h.localName + ')');   // D-212: no click into a frame
  for (let n = h; n; n = up(n))
    if (n === el) return {r: 'ok', vx, vy};
  const b = el.getBoundingClientRect();
  const box = [R(b.left + ax), R(b.top + ay), R(b.width), R(b.height)];
  const px = a.x, py = a.y;
  const diag = {target: el.localName, box, point: [R(px), R(py)],
                dx: R(Math.max(box[0] - px, 0, px - box[0] - box[2])), dy: R(Math.max(box[1] - py, 0, py - box[1] - box[3])),
                hit: h ? h.localName : null, rel: 'none'};
  if (h) {
    let anc = false;
    for (let n = up(el); n; n = up(n)) if (n === h) { anc = true; break; }
    const hs = getComputedStyle(h);
    diag.rel = anc ? 'an ancestor of the target' : 'not related to the target';
    diag.position = hs.position;
    diag.transparent = hs.backgroundColor === 'rgba(0, 0, 0, 0)' || hs.backgroundColor === 'transparent';
  }
  return {r: 'stale', why: 'another element is at the point' + (h ? ' (' + h.localName + ')' : ''), diag};
}"""

# 10.12 step 4 (D-200): the page's reaction to the click's scroll: two animation frames, then
# no DOM mutation and no change of the page's size or element count for a.quiet ms, at most a.max
SCROLL_SETTLE_JS = r"""async (a) => {
  const t0 = performance.now();
  await new Promise(r => { let done = false; const f = () => { if (!done) { done = true; r(); } };
    requestAnimationFrame(() => requestAnimationFrame(f)); setTimeout(f, 100); });
  let last = performance.now();
  const mo = new MutationObserver(() => { last = performance.now(); });
  mo.observe(document, {subtree: true, childList: true, attributes: true, characterData: true});
  const sig = () => [document.documentElement.scrollWidth, document.documentElement.scrollHeight,
                     document.getElementsByTagName('*').length].join(',');
  let s = sig();
  try {
    for (;;) {
      const now = performance.now(), s2 = sig();
      if (s2 !== s) { s = s2; last = now; }
      if (now - last >= a.quiet) return [true, Math.round(now - t0)];
      if (now - t0 >= a.max) return [false, Math.round(now - t0)];
      await new Promise(r => setTimeout(r, 50));
    }
  } finally { mo.disconnect(); }
}"""

SELECT_JS = "function (el, a) { el.select(); return el.value.length; }"

# step 6: until no DOM mutation and no change of the page's size or element count for
# quiet_ms, at most max_ms
SETTLE_JS = r"""async (a) => {
  const t0 = performance.now();
  let last = t0;
  const mo = new MutationObserver(() => { last = performance.now(); });
  mo.observe(document, {subtree: true, childList: true, attributes: true, characterData: true});
  const sig = () => [document.documentElement.scrollWidth, document.documentElement.scrollHeight,
                     document.getElementsByTagName('*').length].join(',');
  let s = sig();
  try {
    for (;;) {
      await new Promise(r => setTimeout(r, 100));
      const now = performance.now(), s2 = sig();
      if (s2 !== s) { s = s2; last = now; }
      if (now - last >= a.quiet) return [true, Math.round(now - t0)];
      if (now - t0 >= a.max) return [false, Math.round(now - t0)];
    }
  } finally { mo.disconnect(); }
}"""

ENTER = {"key": "Enter", "code": "Enter", "windowsVirtualKeyCode": 13, "nativeVirtualKeyCode": 13}
BACKSPACE = {"key": "Backspace", "code": "Backspace", "windowsVirtualKeyCode": 8, "nativeVirtualKeyCode": 8}


def load_key(cdp):
    """The page load shown (PROTOCOL.md 9.1): the main frame and its loader. A new document
    has a new loader; history.pushState and fragment navigations keep it."""
    f = cdp.send("Page.getFrameTree")["frameTree"]["frame"]
    return (f["id"], f.get("loaderId"))


def lost_context(e):
    """True if e (or what it was raised from) says the document of an execution context is gone."""
    seen = 0
    while e is not None and seen < 5:
        if any(m in str(e).lower() for m in LOST_CONTEXT):
            return True
        e, seen = e.__cause__ or e.__context__, seen + 1
    return False


def history_index(cdp):
    return cdp.send("Page.getNavigationHistory").get("currentIndex", 0)


def hit_note(d):
    """A failed hit test (D-200), for the log: element names and boxes, never text or values."""
    out = (f"hit test: the target <{d.get('target')}> is now at {d['box'][0]},{d['box'][1]} "
           f"{d['box'][2]}x{d['box'][3]} (page px), {d.get('dx', 0)},{d.get('dy', 0)} px from the point "
           f"{d['point'][0]},{d['point'][1]}; ")
    if d.get("hit") is None:
        return out + "nothing at the point"
    return out + (f"found <{d['hit']}>, {d.get('rel')}, position {d.get('position')}"
                  + (", transparent" if d.get("transparent") else ""))


def same_page(a, b):
    """Two Page objects show the same thing (step 6: "if anything visible differs")."""
    if a is None or b is None:
        return False
    if (a.url, a.title, a.w, a.h, a.bg, a.fonts) != (b.url, b.title, b.w, b.h, b.bg, b.fonts):
        return False
    if a.objects != b.objects:
        return False
    def imgs(p):
        return {k: (v.candidate is None, v.reason, v.glyph) for k, v in p.images.items()}
    return imgs(a) == imgs(b)


class Replaced(Exception):
    """The page load changed while the page was captured after the dispatch (D-207)."""


class Interaction:
    """One CLICK or INPUT_TEXT on the worker (Worker.interact). job: gen, seq, op ("click" or
    "text"), origin (time.monotonic() of receipt), deadline, load (the page load of the latest
    document), shown (its Page), bid and kind of the target, and for a click x, y, sx, sy (css
    px) and layer, for text text (str, line breaks as LF), submit, vkey, multiline."""

    def __init__(self, w, job):
        self.w, self.job = w, job
        self.b = w.browser
        self.dispatched = False
        self.dispatches = 0             # D-207: the dispatch (step 5) is entered at most once ...
        self.recovered = False          # ... and the recovery after the dispatch at most once
        self.seen = 0                   # navigation requests accounted for since the dispatch
        self.completing = False         # step 6 is running: its captures are checked afterwards
        self.cap_load = self.cap_nav = None     # the page load and navigation count when its last capture began
        self.cap_failed = False         # its last capture raised (the only errors D-207 recovers from)
        self.flags = 0

    def log(self, text):
        self.w.log(f"interaction {self.job['seq']}: {text}")

    def answer(self, outcome, doc=None, **kw):
        """The result for the session: outcome, flags, and doc None, "refresh" or "new"
        with page, url, size and load, or fragment (a URL)."""
        out = {"outcome": outcome, "flags": self.flags if outcome in (NO_CHANGE, REFRESHED, NAVIGATED, FAILED)
               else 0, "doc": doc}
        out.update(kw)
        return out

    def begin_dispatch(self):
        """Marks the dispatch (step 5). Never entered twice, and never after a recovery: the
        interaction is not replayed, whatever went wrong after it (D-207)."""
        if self.dispatches or self.recovered:
            raise AssertionError("the interaction was already dispatched")
        self.dispatches += 1
        self.dispatched = True

    def run(self):
        if self.job.get("frame"):
            return self.run_frame()
        w, b, job = self.w, self.b, self.job
        cdp = b.cdp
        w.check(job)
        b.close_popups()
        b.guard.take()
        if load_key(cdp) != job["load"]:
            self.log("the page navigated by itself since the document")
            return self.new_load(STALE)
        world = World.of(cdp)
        world.fresh()
        a = {"op": job["op"], "kind": job["kind"], "multiline": bool(job.get("multiline")),
             "line_break": "\n" in job.get("text", ""), "submit": bool(job.get("submit")),
             "vkey": job.get("vkey"), "x": job.get("x", 0), "y": job.get("y", 0),
             "sx": job.get("sx", 0), "sy": job.get("sy", 0), "layer": job.get("layer"),
             "phase": "scroll" if job["op"] == "click" else None}
        oid, r = None, {}
        nav_a = b.nav_requests
        try:
            oid = world.resolve(job["bid"], GROUP)
            if oid is None:
                return self.stale("the element is gone")
            r = world.call_on(INTERACT_JS, oid, a, GROUP) or {}
            if job["op"] == "click" and r.get("r") == "ok":
                # D-200: the page reacts to the restored scroll, then everything is checked again
                # (item 1 first) and the hit test runs; the dispatch follows at once
                if r.get("moved", 0) > 1:
                    t_w = time.monotonic()
                    ok, ms = world.run(SCROLL_SETTLE_JS, {"quiet": SCROLL_QUIET_MS, "max": SCROLL_SETTLE_MAX_MS})
                    took = int((time.monotonic() - t_w) * 1000)
                    self.log(f"scrolled {r['moved']} px; the page " + (f"settled in {ms} ms" if ok
                             else f"still changing after {ms} ms") + f" ({took} ms); checking again")
                    if load_key(cdp) != job["load"] or b.nav_requests > nav_a:
                        return self.navigated_meanwhile(nav_a, "during the wait after the scroll")
                    if took > SCROLL_SETTLE_MAX_MS + SCROLL_WAIT_SLACK_MS:
                        return self.stale(f"the page took {took} ms to react to the scroll")
                r = world.call_on(INTERACT_JS, oid, dict(a, phase="hit"), GROUP) or {}
        except Exception as e:         # the document went away during the checks
            if load_key(cdp) != job["load"]:
                self.log("the page navigated during the checks")
                return self.new_load(STALE)
            return self.stale(f"the checks failed ({type(e).__name__})")
        if r.get("r") == "refused":
            self.log(f"refused: {r.get('why')}")
            return self.answer(REFUSED)
        if r.get("r") != "ok":
            if r.get("diag"):
                self.log(hit_note(r["diag"]))
            return self.stale(r.get("why") or "?")
        if time.monotonic() > job["origin"] + DISPATCH_MAX_S:
            self.log(f"expired before its dispatch ({time.monotonic() - job['origin']:.1f} s after receipt)")
            return self.answer(STALE)
        if job["op"] == "click" and b.nav_requests > nav_a:
            return self.navigated_meanwhile(nav_a, "during the checks")
        nav0, url0, hist0 = b.nav_requests, b.page.url, history_index(cdp)
        if job["op"] == "click":
            self.begin_dispatch()
            for t, buttons in (("mousePressed", 1), ("mouseReleased", 0)):
                cdp.send("Input.dispatchMouseEvent", {"type": t, "x": r["vx"], "y": r["vy"], "button": "left",
                                                      "buttons": buttons, "clickCount": 1})
            self.log(f"clicked at {r['vx']:.1f},{r['vy']:.1f} (viewport)")
        else:
            res = self.enter(world, oid, a)
            if res is not None:
                return res
        world.release(GROUP)
        return self.complete(nav0, url0, hist0)

    def run_frame(self):
        """A CLICK on a region inside a frame (D-214, 10.12 step 4 item 4.4): the main document's
        frame element as an owner (scroll restored, its content box, nothing over it), then every
        level of the chain: the frame element shows the same frame, the frame's load and visible
        state (digest) are the document's, the next frame element or the target; all state checks
        first, then the hit tests innermost first and the main document last, then the dispatch at
        the main viewport point. The server never scrolls a frame."""
        w, b, job = self.w, self.b, self.job
        cdp = b.cdp
        chain = job["frame"]["chain"]
        w.check(job)
        b.close_popups()
        b.guard.take()
        if load_key(cdp) != job["load"]:
            self.log("the page navigated by itself since the document")
            return self.new_load(STALE)
        world = World.of(cdp)
        world.fresh()
        a = {"op": "owner", "box": list(chain[0]["box"]), "x": job["x"], "y": job["y"], "sx": job["sx"],
             "sy": job["sy"], "layer": job.get("layer"), "phase": "scroll"}
        nav_a = b.nav_requests
        levels = []
        try:
            oid = world.resolve(chain[0]["owner"], GROUP)
            if oid is None:
                return self.stale("the frame element is gone")
            r = world.call_on(INTERACT_JS, oid, a, GROUP) or {}
            if r.get("r") == "ok" and r.get("moved", 0) > 1:
                t_w = time.monotonic()
                ok, ms = world.run(SCROLL_SETTLE_JS, {"quiet": SCROLL_QUIET_MS, "max": SCROLL_SETTLE_MAX_MS})
                took = int((time.monotonic() - t_w) * 1000)
                self.log(f"scrolled {r['moved']} px; the page " + (f"settled in {ms} ms" if ok
                         else f"still changing after {ms} ms") + f" ({took} ms); checking again")
                if load_key(cdp) != job["load"] or b.nav_requests > nav_a:
                    return self.navigated_meanwhile(nav_a, "during the wait after the scroll")
                if took > SCROLL_SETTLE_MAX_MS + SCROLL_WAIT_SLACK_MS:
                    return self.stale(f"the page took {took} ms to react to the scroll")
            if r.get("r") == "ok":
                r = world.call_on(INTERACT_JS, oid, dict(a, phase="state"), GROUP) or {}
            if r.get("r") == "ok":
                r = self.frame_levels(world, r, chain, levels)
            if r.get("r") == "ok":
                # the hit tests, innermost first: an overlay over the frame is the likeliest change
                for fw, eo, arg in reversed(levels):
                    r = fw.call_on(FRAME_CHECK_JS, eo, dict(arg, phase="hit"), GROUP) or {}
                    if r.get("r") != "ok":
                        break
            if r.get("r") == "ok":
                if time.monotonic() > job["origin"] + DISPATCH_MAX_S:
                    self.log(f"expired before its dispatch ({time.monotonic() - job['origin']:.1f} s after receipt)")
                    return self.answer(STALE)
                r = world.call_on(INTERACT_JS, oid, dict(a, phase="hit"), GROUP) or {}
        except Exception as e:         # a document went away during the checks
            if load_key(cdp) != job["load"]:
                self.log("the page navigated during the checks")
                return self.new_load(STALE)
            return self.stale(f"the checks inside the frame failed ({type(e).__name__})")
        finally:
            for fw, _, _ in levels:
                fw.release(GROUP)
        if r.get("r") == "refused":
            self.log(f"refused: {r.get('why')}")
            return self.answer(REFUSED)
        if r.get("r") != "ok":
            return self.stale(r.get("why") or "?")
        if b.nav_requests > nav_a:
            return self.navigated_meanwhile(nav_a, "during the checks")
        nav0, url0, hist0 = b.nav_requests, b.page.url, history_index(cdp)
        self.begin_dispatch()
        for t, buttons in (("mousePressed", 1), ("mouseReleased", 0)):
            cdp.send("Input.dispatchMouseEvent", {"type": t, "x": r["vx"], "y": r["vy"], "button": "left",
                                                  "buttons": buttons, "clickCount": 1})
        self.log(f"clicked at {r['vx']:.1f},{r['vy']:.1f} (viewport), inside a frame ({len(chain)} levels)")
        world.release(GROUP)
        return self.complete(nav0, url0, hist0)

    def frame_levels(self, world, r, chain, levels):
        """The state checks of every level of the chain (10.12 step 4 items 4.4.1 to 4.4.4), from
        the main document's frame element inwards; levels receives (world, element, arguments)
        for the hit tests, with the point mapped into each frame's viewport."""
        b, job = self.b, self.job
        px, py = r["cx"], r["cy"]
        parent = b.cdp
        for i, lv in enumerate(chain):
            node = parent.send("DOM.describeNode", {"backendNodeId": lv["owner"]})["node"]
            if node.get("frameId") != lv["frame"]:
                return {"r": "stale", "why": "the frame element shows another frame"}
            s = self.w.frame_sessions.session_for(b.page, parent, lv["frame"])
            if s is None:
                return {"r": "stale", "why": "the frame is gone"}
            if frame_loader(s, lv["frame"]) != lv["loader"]:
                return {"r": "stale", "why": "the frame navigated since the document"}
            fw = World.of(s, lv["frame"])
            fw.fresh()
            last = i == len(chain) - 1
            eo = fw.resolve(job["bid"] if last else chain[i + 1]["owner"], GROUP)
            if eo is None:
                return {"r": "stale", "why": "the element inside the frame is gone"}
            arg = {"role": "target" if last else "owner", "kind": job["kind"],
                   "box": None if last else list(chain[i + 1]["box"]), "phase": "state",
                   "max_nodes": SCAN_NODES_MAX, "px": px, "py": py}
            levels.append((fw, eo, arg))
            rr = fw.call_on(FRAME_CHECK_JS, eo, arg, GROUP) or {}
            if rr.get("r") != "ok":
                return rr
            if list(rr.get("digest") or ()) != list(lv["digest"]):
                return {"r": "stale", "why": "the frame's content changed"}
            if [rr.get("w"), rr.get("h")] != list(lv["size"]):
                return {"r": "stale", "why": "the frame's viewport changed"}
            if not last:
                cb = rr["cb"]
                px, py = px - cb[0], py - cb[1]
            parent = s
        return {"r": "ok"}

    def enter(self, world, oid, a):
        """10.12 step 5 for INPUT_TEXT: focus, check again, enter, check before Enter. None
        when the text was entered (with or without Enter), else the answer."""
        b, job = self.b, self.job
        cdp = b.cdp
        self.begin_dispatch()           # focusing may run page code
        try:
            cdp.send("DOM.focus", {"backendNodeId": job["bid"]})
            nav_f = b.nav_requests
            if load_key(cdp) != job["load"]:
                r = {"r": "stale", "why": "the page navigated after the focus"}
            else:
                r = world.call_on(INTERACT_JS, oid, dict(a, op="focused"), GROUP) or {}
        except Exception as e:
            r = {"r": "stale", "why": f"the field could not be focused ({type(e).__name__})"}
        if r.get("r") != "ok":
            self.log(f"nothing entered: {r.get('why')}")
            if load_key(cdp) != job["load"] or b.nav_requests > nav_f:
                self.wait_navigation(nav_f)
                if load_key(cdp) != job["load"]:
                    return self.new_load(STALE)
            return self.refresh(STALE, STALE)
        n = world.call_on(SELECT_JS, oid, None, GROUP) or 0
        text = job["text"]
        if text:
            cdp.send("Input.insertText", {"text": text})
        elif n:
            for t in ("rawKeyDown", "keyUp"):
                cdp.send("Input.dispatchKeyEvent", dict(BACKSPACE, type=t))
        self.log(f"entered {len(text)} characters")
        if job.get("submit"):
            try:
                ok = b.nav_requests == nav_f and load_key(cdp) == job["load"]
                r = world.call_on(INTERACT_JS, oid, dict(a, op="enter"), GROUP) if ok else \
                    {"r": "stale", "why": "a navigation started after the focus"}
            except Exception as e:
                r = {"r": "stale", "why": f"the check before Enter failed ({type(e).__name__})"}
            if (r or {}).get("r") == "ok":
                cdp.send("Input.dispatchKeyEvent", dict(ENTER, type="keyDown", text="\r", unmodifiedText="\r"))
                cdp.send("Input.dispatchKeyEvent", dict(ENTER, type="keyUp"))
                self.log("Enter sent")
            else:
                self.flags |= NOT_SUBMITTED
                self.log(f"Enter not sent: {(r or {}).get('why')}")
        return None

    # ------------------------------------------------ completion (step 6)
    def complete(self, nav0, url0, hist0):
        """Step 6. A capture that fails because the document was replaced meanwhile gets one
        bounded recovery (D-207); nothing is dispatched again."""
        self.seen, self.completing = nav0, True
        try:
            return self.settle_and_capture(nav0, url0, hist0)
        except Exception as e:
            return self.recover(e, url0, hist0)

    def settle_and_capture(self, nav0, url0, hist0):
        b, job = self.b, self.job
        cdp = b.cdp
        self.settle(nav0)
        if b.popups:
            return self.popup()
        if b.nav_requests > nav0 or load_key(cdp) != job["load"]:
            self.wait_navigation(nav0)
            if load_key(cdp) != job["load"]:
                return self.new_load(NAVIGATED)
            self.log("a navigation started but did not replace the page")
            self.settle(b.nav_requests)
        self.seen = b.nav_requests
        return self.same_page_end(url0, hist0, recheck=True)

    def same_page_end(self, url0, hist0, recheck=False):
        """A fragment of the document, or the page captured again and compared. recheck: a
        navigation that started after the settling is looked for first, immediately before the
        capture (D-207)."""
        b, job = self.b, self.job
        cdp = b.cdp
        url1 = b.page.url
        if url1 != url0 and urldefrag(url1)[0] == urldefrag(url0)[0] and history_index(cdp) > hist0:
            self.log("navigated to a fragment of the document")
            return self.answer(NAVIGATED, fragment=url1)
        if recheck and (b.nav_requests > self.seen or load_key(cdp) != job["load"]):
            self.log("a navigation started after the page settled")
            self.wait_navigation(self.seen)
            self.seen = b.nav_requests
            if load_key(cdp) != job["load"]:
                return self.new_load(NAVIGATED, wait=False)
            self.log("it did not replace the page")
            url1 = b.page.url
        return self.refresh(REFRESHED, NO_CHANGE, push=url1 != url0 and history_index(cdp) > hist0)

    def recover(self, err, url0, hist0):
        """D-207: the step 6 capture failed after the dispatch. If the document may have been
        replaced (the page load changed, a navigation started since the dispatch, or the error
        says an execution context is gone), the navigation is waited for (bounded by the
        deadline) and the page is captured once more: a document of the new page load if there
        is one (NAVIGATED), else the same-page capture step 6 would have made. A failure of that
        capture, or no time left, is the original failure (FAILED). The interaction is not
        dispatched again; a stop or the deadline is never recovered from."""
        from .worker import Abandoned, Overdue
        w, b, job = self.w, self.b, self.job
        cdp = b.cdp
        if isinstance(err, (Abandoned, Overdue)) or w.stale(job) or (w.cur or {}).get("ended"):
            raise err
        if not self.cap_failed or self.recovered:       # an error outside a capture stays what it was
            raise err
        why = []
        try:
            if load_key(cdp) != self.cap_load:
                why.append("the page load changed")
        except Exception:
            pass
        if b.nav_requests > self.cap_nav:
            why.append("a navigation started")
        if lost_context(err):
            why.append("the execution context was lost")
        if isinstance(err, Replaced) and not why:
            why.append("the page load changed")
        if not why:
            raise err
        self.recovered = True
        if time.monotonic() >= self.capture_by():
            self.log(f"the capture failed ({type(err).__name__}), and no second capture is possible: "
                     "no time is left before the deadline")
            raise err
        try:
            self.wait_navigation(self.cap_nav)
            changed = load_key(cdp) != job["load"]
        except (Abandoned, Overdue):
            raise
        except Exception as e:
            self.log(f"the capture failed ({type(err).__name__}), and no second capture is possible: "
                     f"the page could not be examined ({type(e).__name__})")
            raise err
        if time.monotonic() >= self.capture_by():
            self.log(f"the capture failed ({type(err).__name__}), and no second capture is possible: "
                     "no time is left before the deadline")
            raise err
        World.of(cdp).fresh()
        self.log(f"the document was replaced during the capture ({', '.join(why)}): captured again once")
        if changed:
            return self.new_load(NAVIGATED, wait=False)
        return self.same_page_end(url0, hist0)

    def settle(self, nav0):
        """No layout or DOM change for SETTLE_QUIET_MS, at most SETTLE_MAX_MS; ends early when
        a navigation starts (the document may be replaced while the script runs)."""
        b = self.b
        try:
            if b.nav_requests > nav0:
                return
            w = World.of(b.cdp)
            w.fresh()
            ok, ms = w.run(SETTLE_JS, {"quiet": SETTLE_QUIET_MS, "max": SETTLE_MAX_MS})
            self.log(f"page settled in {ms} ms" if ok else f"page still changing after {ms} ms: captured as it is")
        except Exception:
            self.log("the document changed while settling")

    def wait_navigation(self, nav0):
        """Until the navigation replaced the document, or its requests ended without that,
        bounded by the deadline; then the new document's load event and network idle, as a load."""
        from playwright.sync_api import TimeoutError as PlaywrightTimeout
        b, job, cdp = self.b, self.job, self.b.cdp
        t_end = min(time.monotonic() + NAV_COMMIT_S, self.capture_by())
        ended_at = None
        while time.monotonic() < t_end:
            self.w.check(job)
            if load_key(cdp) != job["load"]:
                break
            if b.nav_done >= b.nav_requests:
                ended_at = ended_at or time.monotonic()
                if time.monotonic() - ended_at >= NAV_GRACE_S:
                    return
            b.page.wait_for_timeout(50)
        if load_key(cdp) == job["load"]:
            return
        left_ms = max(1000, int((self.capture_by() - time.monotonic()) * 1000))
        try:
            b.page.wait_for_load_state("load", timeout=left_ms)
            b.page.wait_for_load_state("networkidle", timeout=min(NETWORK_IDLE_MS, left_ms))
        except PlaywrightTimeout:
            pass

    def capture_by(self):
        """The latest moment a capture may start and still be converted before the deadline."""
        from .convert import CAPTURE_RESERVE_S
        return self.job["deadline"] - CAPTURE_RESERVE_S

    def popup(self):
        """The click opened a page (target=_blank, window.open): it is closed, and its address
        is loaded in the tab as a navigation (one tab per session)."""
        b = self.b
        url = None
        for p in list(b.popups):
            try:
                if p.url in ("", "about:blank"):
                    p.wait_for_load_state("commit", timeout=int(POPUP_URL_S * 1000))
                url = url or (p.url if p.url not in ("", "about:blank") else None)
            except Exception:
                pass
        b.close_popups()
        if not url:
            self.log("a page was opened without an address: closed")
            return self.refresh(REFRESHED, NO_CHANGE)
        self.log("a new page was opened: loaded in the tab instead")
        err = self.w.navigate({"gen": self.job["gen"], "url": url, "alt": None, "referer": b.page.url})
        if err:
            return self.answer(NAVIGATED, doc="new", error=err)
        return self.new_load(NAVIGATED, wait=False)

    def capture(self, acquire):
        """Worker.capture_for; after the dispatch (step 6), a page load that is no longer the
        one the capture began with means the document was replaced during it (D-207)."""
        self.cap_failed = False
        try:
            self.cap_load, self.cap_nav = load_key(self.b.cdp), self.b.nav_requests
            page, size, key = self.w.capture_for(self.job, acquire=acquire)
            if self.completing and load_key(self.b.cdp) != key:
                raise Replaced("the page load changed during the capture")
        except Exception:
            self.cap_failed = self.completing
            raise
        return page, size, key

    def new_load(self, outcome, wait=True):
        """A document of the page load shown now (no SAME_PAGE)."""
        if wait:
            self.wait_navigation(self.b.nav_requests)
        page, size, key = self.capture(True)
        return self.answer(outcome, doc="new", page=page, url=page.url, size=size, load=key)

    def refresh(self, if_changed, if_same, push=False):
        """Captures the page again: a refresh (SAME_PAGE, RESTORE) if anything visible differs
        from the document shown, else nothing."""
        page, size, key = self.capture(False)
        if key != self.job["load"]:
            return self.answer(if_changed if if_changed != REFRESHED else NAVIGATED, doc="new", page=page,
                               url=page.url, size=size, load=key)
        if same_page(page, self.job["shown"]):
            return self.answer(if_same)
        return self.answer(if_changed, doc="refresh", page=page, url=page.url, size=size, load=key, push=push)

    def navigated_meanwhile(self, nav_a, when):
        """A navigation the page started itself while a click was checked (D-200): nothing is
        clicked; STALE with a document of the new page load, or after a refresh if the
        navigation did not replace the page."""
        self.log(f"the page started a navigation {when}: nothing clicked")
        self.wait_navigation(nav_a)
        if load_key(self.b.cdp) != self.job["load"]:
            return self.new_load(STALE)
        return self.stale("a navigation started by the page did not replace it")

    def stale(self, why):
        """10.12 step 4: STALE, after a refresh of the page as it is when it differs."""
        self.log(f"stale: {why}")
        return self.refresh(STALE, STALE)
