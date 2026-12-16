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
GROUP = "splitweb-interact"

# The checks of 10.12 step 4 (op "click", "text"), 5.2 (op "focused") and 5.4 (op "enter"),
# in one call. a: {op, kind, multiline, line_break, submit, vkey, x, y, sx, sy, layer}.
INTERACT_JS = r"""function (el, a) {
  const TEXTY = ['text', 'search', 'email', 'url', 'tel', 'number', 'password'];
  const BUTTONS = ['submit', 'button', 'reset', 'image'];
  const HTML = 'http://www.w3.org/1999/xhtml';
  const no = (r, why) => ({r, why});
  function kindOf(e, cs) {
    const n = e.localName, h = e.namespaceURI === HTML;
    if (h && n === 'input') {
      const t = e.type;
      return TEXTY.includes(t) ? 3 : (t === 'checkbox' || t === 'radio') ? 4 : BUTTONS.includes(t) ? 2 : 0;
    }
    if (h && n === 'textarea') return 3;
    if (h && n === 'a' && e.hasAttribute('href')) return 1;
    if (h && (n === 'button' || n === 'summary')) return 2;
    if ((e.getAttribute('role') || '').toLowerCase().split(/\s+/).includes('button')) return 2;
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
    if (multi || el.localName !== 'input' || !TEXTY.includes(el.type)) return no('stale', 'not a single-line field');
    if (el.matches(':disabled') || el.readOnly) return no('stale', 'the field is disabled or read-only');
    if (el.type === 'password') return no('stale', 'the field is a password field');
    return {r: 'ok'};
  }
  if (kindOf(el, cs) !== a.kind) return no('stale', 'the element is of another kind');
  if (el.matches(':disabled')) return no('refused', 'the element is disabled');
  if (a.op !== 'click') {
    if (el.readOnly) return no('refused', 'the field is read-only');
    if (el.type === 'password') return no('refused', 'the field is a password field');
    if (a.line_break && !multi) return no('refused', 'a line break for a single-line field');
    if (a.submit && multi) return no('refused', 'SUBMIT for a multi-line field');
    if (multi !== a.multiline) return no('stale', 'the field changed between single- and multi-line');
    const v = el.value;
    if (!a.vkey || v.length !== a.vkey[0] || crc(v) !== a.vkey[1]) return no('stale', 'the field\'s value changed');
    if (a.op === 'focused' && !focused()) return no('stale', 'the field did not receive the focus');
    return {r: 'ok', length: v.length};
  }
  scrollTo(a.sx, a.sy);
  const ax = scrollX, ay = scrollY;
  if (Math.abs(ax - a.sx) > 1 || Math.abs(ay - a.sy) > 1) return no('stale', 'the scroll position was not reached');
  let vx = a.x - ax, vy = a.y - ay;
  const L = a.layer;
  if (L && L.mode === 1) { vx = a.x; vy = a.y; }
  if (L && L.mode === 2) {
    const sy = Math.round(ay), B = Math.round(L.y), H = Math.round(L.y + L.h) - B;
    const shift = Math.min(Math.max(sy + Math.round(L.top) - B, 0), Math.max(0, Math.round(L.limit) - (B + H)));
    vy = a.y - ay + shift;
  }
  if (!(vx >= 0 && vy >= 0 && vx < innerWidth && vy < innerHeight)) return no('stale', 'the point is outside the viewport');
  let h = document.elementFromPoint(vx, vy);
  while (h && h.shadowRoot) {
    const i = h.shadowRoot.elementFromPoint(vx, vy);
    if (!i || i === h) break;
    h = i;
  }
  for (let n = h; n; n = n.nodeType === 11 ? n.host : n.parentNode)
    if (n === el) return {r: 'ok', vx, vy};
  return no('stale', 'another element is at the point' + (h ? ' (' + h.localName + ')' : ''));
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


def history_index(cdp):
    return cdp.send("Page.getNavigationHistory").get("currentIndex", 0)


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


class Interaction:
    """One CLICK or INPUT_TEXT on the worker (Worker.interact). job: gen, seq, op ("click" or
    "text"), origin (time.monotonic() of receipt), deadline, load (the page load of the latest
    document), shown (its Page), bid and kind of the target, and for a click x, y, sx, sy (css
    px) and layer, for text text (str, line breaks as LF), submit, vkey, multiline."""

    def __init__(self, w, job):
        self.w, self.job = w, job
        self.b = w.browser
        self.dispatched = False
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

    def run(self):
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
        try:
            oid = world.resolve(job["bid"], GROUP)
            if oid is None:
                return self.stale("the element is gone")
            a = {"op": job["op"], "kind": job["kind"], "multiline": bool(job.get("multiline")),
                 "line_break": "\n" in job.get("text", ""), "submit": bool(job.get("submit")),
                 "vkey": job.get("vkey"), "x": job.get("x", 0), "y": job.get("y", 0),
                 "sx": job.get("sx", 0), "sy": job.get("sy", 0), "layer": job.get("layer")}
            r = world.call_on(INTERACT_JS, oid, a, GROUP) or {}
        except Exception as e:         # the document went away during the checks
            if load_key(cdp) != job["load"]:
                self.log("the page navigated during the checks")
                return self.new_load(STALE)
            return self.stale(f"the checks failed ({type(e).__name__})")
        if r.get("r") == "refused":
            self.log(f"refused: {r.get('why')}")
            return self.answer(REFUSED)
        if r.get("r") != "ok":
            return self.stale(r.get("why") or "?")
        if time.monotonic() > job["origin"] + DISPATCH_MAX_S:
            self.log(f"expired before its dispatch ({time.monotonic() - job['origin']:.1f} s after receipt)")
            return self.answer(STALE)
        nav0, url0, hist0 = b.nav_requests, b.page.url, history_index(cdp)
        if job["op"] == "click":
            self.dispatched = True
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

    def enter(self, world, oid, a):
        """10.12 step 5 for INPUT_TEXT: focus, check again, enter, check before Enter. None
        when the text was entered (with or without Enter), else the answer."""
        b, job = self.b, self.job
        cdp = b.cdp
        self.dispatched = True          # focusing may run page code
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
        url1 = b.page.url
        if url1 != url0 and urldefrag(url1)[0] == urldefrag(url0)[0] and history_index(cdp) > hist0:
            self.log("navigated to a fragment of the document")
            return self.answer(NAVIGATED, fragment=url1)
        return self.refresh(REFRESHED, NO_CHANGE, push=url1 != url0 and history_index(cdp) > hist0)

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

    def new_load(self, outcome, wait=True):
        """A document of the page load shown now (no SAME_PAGE)."""
        if wait:
            self.wait_navigation(self.b.nav_requests)
        page, size, key = self.w.capture_for(self.job, acquire=True)
        return self.answer(outcome, doc="new", page=page, url=page.url, size=size, load=key)

    def refresh(self, if_changed, if_same, push=False):
        """Captures the page again: a refresh (SAME_PAGE, RESTORE) if anything visible differs
        from the document shown, else nothing."""
        page, size, key = self.w.capture_for(self.job, acquire=False)
        if key != self.job["load"]:
            return self.answer(if_changed if if_changed != REFRESHED else NAVIGATED, doc="new", page=page,
                               url=page.url, size=size, load=key)
        if same_page(page, self.job["shown"]):
            return self.answer(if_same)
        return self.answer(if_changed, doc="refresh", page=page, url=page.url, size=size, load=key, push=push)

    def stale(self, why):
        """10.12 step 4: STALE, after a refresh of the page as it is when it differs."""
        self.log(f"stale: {why}")
        return self.refresh(STALE, STALE)
