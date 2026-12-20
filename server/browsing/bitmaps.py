"""Selective bitmap fallback (milestone 2 phase 3, checkpoint 3.1, D-096).

Content the conversion cannot express with protocol primitives (an <img>, an inline
<svg>, a <canvas>, a masked icon, an icon-font glyph) is shown as a bitmap cropped from
Chromium's screenshot of the page, at the element's box: same position and size, the
ancestors' clip applied, in the element's paint order. Everything else stays native.

During conversion the converter only *asks* for bitmaps (request()); resolve() then
captures the ones that may be captured and turns them into images of the session
(protocol 0.4, C2g g3):
- the protocol has no transparency: a crop holds what Chromium painted in that box,
  background included, so it is exact where it is placed;
- requests are taken in planner order (IMAGES.md §11.5): glyphs first (characters without
  a windows-1252 form, D-098), then from the top of the page down, then left to right; frame
  boxes (D-212) come after all of them, in the same order among themselves;
- the capture limits of D-137 U6 (swcore.imgsrc.CaptureLimits) decide which boxes are
  captured at all: none when the client has no room (C1, TOO_LARGE), none past 16 times
  its room (C2, CACHE_FULL) or past 8 Mpx per document (C3, UNAVAILABLE); a box no form of
  which could be eligible is TOO_LARGE without capture;
- each crop is keyed by its content (D-137 U8: size and SHA-256 of its 8-bit RGB pixels):
  identical crops are one image, drawn as many times as needed;
- its candidate forms (RAW, DEFLATE, JPEG; swcore.imgenc) are encoded once per content in
  the session's candidate store (D-137 U7), in this (worker) thread, one crop at a time;
- every request gets its DRAW_IMAGE, whose image_id is the image's key in Page.images (an
  imgplan.ImageIn): the session's planner decides at send time what is registered and what
  becomes IMAGE_PLACEHOLDER (glyphs within GLYPH_SHARE, D-137 U5). A box that could not be
  captured is UNAVAILABLE; for a glyph the converter writes "?" instead.

Never the whole page: requests are element boxes, and MAX_PAGE_SHARE prevents capturing
a box that covers more than half the page area. For an <img>, that refusal becomes a
placeholder. Frames are exempt (D-230): FRAME_MAX and FRAME_PX_MAX bound them instead.

The pixels come from a source, asked once for all the boxes in resolve():
- ShotSource: a full-page screenshot already taken (tests, stored captures);
- BandSource: screenshots of horizontal bands of the live page that cover the boxes,
  merged when they are close (checkpoint 3.2): the page area without bitmaps is never
  captured. Since D-191 (C2) each band is taken through the viewport, in tiles no larger
  than it: the page is scrolled to the tile and captured as it is shown, without
  captureBeyondViewport, whose cost grew to minutes on some long pages (G10 A1-04: 154 s
  for one call). Fixed and sticky elements that do not belong to the tile are faded out
  while it is taken (opacity only: no layout change), so they are not baked into crops
  further down the page. A tile the page cannot scroll to (content scrolled inside an
  element) is taken the former way. One call slower than SLOW_CAPTURE_S, or the request's
  deadline coming within DEADLINE_MARGIN_S, stops the capture: the boxes not yet taken
  become UNAVAILABLE placeholders, and the document is still sent.
"""
import io
import time

from swcore import imgplan as G
from swcore.imgsrc import CaptureLimits, pixel_key
from swcore.imgresize import RESIZABLE_KINDS

MAX_DIM = 65535             # protocol limit of an image side
BOX_LOG_MAX = 1000          # log only: the most boxes listed in stats["boxes"] (D6 P0)
MAX_PAGE_SHARE = 0.5        # a bitmap never covers more than half the page's area
# Frames (D-212): the pixels Chromium painted for an <iframe>, <frame>, <object> or <embed> box,
# kind "frame". They are planned after every other bitmap, so content images keep the client's
# image budget, the 8 Mpx of C3 and the capture time first, and at most FRAME_MAX boxes and
# FRAME_PX_MAX pixels per document are captured; the rest are UNAVAILABLE placeholders, as is a
# frame over the client's limits. MAX_PAGE_SHARE does not apply to frames (D-230): a frame is
# one element whose box is the content it shows, bounded by these caps instead. Provisional
# values, to be measured on frame-heavy pages.
FRAME_MAX = 16
FRAME_PX_MAX = 2_000_000
# Band merging (D-097). One Page.captureScreenshot call costs about as much as capturing
# one million more pixels in a call (host measurements on G1 and Wikipedia: about
# 100 ms per call, 0.06-0.09 ms per 1 000 px). Two bands are merged when the gap between
# them is smaller than that, measured in pixels at the band's width.
BAND_MERGE_PX = 1_000_000
# Glyphs (checkpoint 3.3, D-098): characters inside text, small, and part of what the
# text says ("P \u2260 NP"): they are planned before the other bitmaps, within
# imgplan.GLYPH_SHARE (1/8) of the room, so that a page full of images further up does not
# turn them into placeholders (D-137 U5).
BAND_MAX_HEIGHT = 8192      # px: bounds one capture's decoded size (8192 x 640 x 3 = 15 MB)


SCROLL_TOLERANCE_PX = 0.5   # the page's scroll against the snapshot's, for the layers' tiles
SLOW_CAPTURE_S = 5.0        # one screenshot call taking longer stops the capture (C2)
DEADLINE_MARGIN_S = 3.0     # no capture call is started this close to the request's deadline

# Fixed and sticky elements, and the page's scroll, while tiles are taken (C2). The list is kept
# on the document under a non-enumerable key; opacity is set and restored through the browser's
# own accessors (C3).
OVERLAYS_JS = r"""([op, arg]) => {
  const K = '__swOverlays';
  const getSt = [];
  for (const C of [self.HTMLElement, self.SVGElement, self.MathMLElement]) {
    const d = C && Object.getOwnPropertyDescriptor(C.prototype, 'style');
    if (d && d.get) getSt.push(d.get);
  }
  const styleOf = (el) => { for (const g of getSt) { try { const s = g.call(el); if (s) return s; } catch (e) {} } return null; };
  const P = CSSStyleDeclaration.prototype;
  const restore = () => {
    const list = document[K] || [];
    for (const o of list) if (o.hidden) {
      const st = styleOf(o.el);
      if (st) { if (o.v) P.setProperty.call(st, 'opacity', o.v, o.p); else P.removeProperty.call(st, 'opacity'); }
      o.hidden = false;
    }
  };
  if (op === 'list') {
    restore();
    const roots = [document], list = [], layers = [];
    // the viewport-fixed layers' roots (LAYER_ROOTS_JS) come first, so that the list's size
    // bound never leaves one out; `layers` holds each one's index in the list
    const L = globalThis.__swLayerRoots || [], seen = new Set();
    for (const el of L) {
      let at = -1;
      try {
        if (el && el.isConnected) {
          const r = el.getBoundingClientRect();
          at = list.length; seen.add(el);
          list.push({el, hidden: false, rect: [r.left + scrollX, r.top + scrollY, r.right + scrollX, r.bottom + scrollY]});
        }
      } catch (e) {}
      layers.push(at);
    }
    for (let i = 0; i < roots.length; i++)
      for (const el of roots[i].querySelectorAll('*')) {
        if (el.shadowRoot) roots.push(el.shadowRoot);
        if (list.length >= 500 || seen.has(el)) continue;
        try {
          const pos = getComputedStyle(el).position;
          if (pos !== 'fixed' && pos !== 'sticky') continue;
          const r = el.getBoundingClientRect();
          if (!(r.width > 0 && r.height > 0)) continue;
          list.push({el, hidden: false, rect: [r.left + scrollX, r.top + scrollY, r.right + scrollX, r.bottom + scrollY]});
        } catch (e) {}
      }
    Object.defineProperty(document, K, {value: list, configurable: true, writable: true, enumerable: false});
    return {scroll: [scrollX, scrollY], rects: list.map(o => o.rect), layers};
  }
  if (op === 'hide') {
    restore();
    const list = document[K] || [];
    let n = 0;
    for (const i of arg) {
      const o = list[i], st = o && styleOf(o.el);
      if (!st) continue;
      o.v = P.getPropertyValue.call(st, 'opacity'); o.p = P.getPropertyPriority.call(st, 'opacity');
      P.setProperty.call(st, 'opacity', '0', 'important'); o.hidden = true; n++;
    }
    return n;
  }
  if (op === 'end') { restore(); delete document[K]; return true; }
  return null;
}"""
# The live elements of the viewport-fixed layers' roots (convert.FIXED_ATTR), by the snapshot's
# backend node ids, kept in the capture's world while the tiles are taken (the page cannot see them)
LAYER_ROOTS_JS = "function (...els) { globalThis.__swLayerRoots = els; return els.length; }"
LAYER_ROOTS_END_JS = "() => { delete globalThis.__swLayerRoots; return 0; }"
SCROLL_JS = r"""([x, y]) => new Promise(done => {
  window.scrollTo({left: x, top: y, behavior: 'instant'});
  let fin = false;
  const f = () => { if (!fin) { fin = true; done([scrollX, scrollY]); } };
  requestAnimationFrame(() => requestAnimationFrame(f)); setTimeout(f, 100);
})"""

# Bitmap owners (D-191 R1), in the capture's world: the elements and text nodes whose boxes
# the bitmaps come from, resolved from the snapshot's backendNodeIds (DOM.resolveNode), kept
# in the world (invisible to the page) while the capture runs, measured in document
# coordinates. A text node's box is that of a Range over it, as the snapshot gives it.
VERIFY_GROUP = "splitweb-verify"
_RECT = r"""const rect = (e) => { try {
    if (!e || !e.isConnected) return null;
    let r;
    if (e.nodeType === 3) { const g = document.createRange(); g.selectNodeContents(e); r = g.getBoundingClientRect(); }
    else if (e.nodeType === 1) r = e.getBoundingClientRect();
    else return null;
    return [r.left + scrollX, r.top + scrollY, r.width, r.height];
  } catch (err) { return null; } };"""
ANCHORS_STASH_JS = "function (...els) { " + _RECT + " globalThis.__swAnchors = els; return els.map(rect); }"
TILE_CHECK_JS = "(idx) => { " + _RECT + """
  const els = globalThis.__swAnchors || [];
  const boxes = idx.map(i => rect(els[i]));
  return [boxes, scrollX, scrollY, innerWidth, innerHeight];
}"""
ANCHORS_END_JS = "() => { delete globalThis.__swAnchors; return 0; }"
ANCHOR_TOLERANCE_PX = 1.0
FLAT_MIN_PX = 8             # D3 (log only): boxes smaller than this on a side are not checked for flatness


def close(m, ref, tol=ANCHOR_TOLERANCE_PX):
    """Two boxes (x, y, w, h) equal within tol px on every side."""
    return len(m) == 4 and all(abs(a - b) <= tol for a, b in zip(m, ref))


class LBox(tuple):
    """A box (x0, y0, x1, y1) of the content of viewport-fixed layer `layer` (its slot), in the
    snapshot's document coordinates: the same four numbers as a document box, but another key
    (equal only to a box of the same layer), because its pixels are taken differently (the layer
    shown, the other layers faded, at the snapshot's scroll)."""
    def __new__(cls, box, layer):
        o = super().__new__(cls, box)
        o.layer = layer
        return o

    def __eq__(self, other):
        return isinstance(other, LBox) and other.layer == self.layer and tuple.__eq__(self, other)

    def __ne__(self, other):
        return not self.__eq__(other)

    def __hash__(self):
        return hash((tuple(self), "layer", self.layer))


class ShotSource:
    """The pixels of a full-page screenshot (decoded PIL image)."""
    def __init__(self, img):
        self.img = img
        self.width, self.height = img.width, img.height
        self.stats = {"captures": 0, "captured_px": 0, "capture_ms": 0}

    def grab(self, boxes):
        return {b: self.img.crop(b) for b in boxes}


def is_flat(img):
    """D3 (log only): the image is at least FLAT_MIN_PX on each side and all its pixels have
    one colour (one pass in Pillow, no copy)."""
    w, h = img.size
    if w < FLAT_MIN_PX or h < FLAT_MIN_PX:
        return False
    e = img.getextrema()
    if e and isinstance(e[0], tuple):
        return all(lo == hi for lo, hi in e)
    return e[0] == e[1]


class BandSource:
    """Screenshots of the live page, one per band of nearby boxes. page: Playwright Page
    whose layout is the one the snapshot was taken from; cdp: its CDP session.

    method "cdp" sends Page.captureScreenshot directly (clip, captureBeyondViewport,
    PNG; browser_protocol.json): no per-call preparation. "playwright" uses
    page.screenshot(), which prepares every call (animations paused, caret hidden)."""
    def __init__(self, page, width, height, merge_px=BAND_MERGE_PX, cdp=None, method="viewport",
                 viewport=None, deadline=None):
        """method: "viewport" (D-191 C2, needs cdp and viewport {"width", "height"}), "cdp" (the
        former capture beyond the viewport) or "playwright". deadline: time.monotonic() value
        after which no capture is started (less DEADLINE_MARGIN_S), or None."""
        self.page, self.width, self.height, self.merge_px = page, width, height, merge_px
        if cdp is None:
            method = "playwright"
        elif method == "viewport" and not (viewport and viewport.get("width") and viewport.get("height")):
            viewport = page.viewport_size if page is not None else None   # never beyond the viewport
            if not (viewport and viewport.get("width") and viewport.get("height")):
                raise ValueError("viewport capture without a viewport size")
        self.cdp, self.method, self.viewport, self.deadline = cdp, method, viewport, deadline
        self.cancel = None          # a function: True when the capture is no longer wanted
        self.layer_roots = []       # backendNodeIds of the viewport-fixed layers' roots, by slot
        self.layer_at = []          # their indices in the overlay list, by slot (-1: none)
        self.cur = None             # the layer whose boxes are being taken, or None
        self.snapshot_scroll = None  # the scroll (x, y) the snapshot was taken at, for the layers
        self.world = None
        if cdp is not None:
            from .world import World
            self.world = World.of(cdp)
        self.anchor_of, self.refs, self.k0, self.bad, self.why = {}, {}, None, set(), {}
        self.lost, self.seen, self.hidden = set(), {}, None
        self.stats = {"captures": 0, "captured_px": 0, "capture_ms": 0}
        if method == "viewport":
            self.stats.update({"tiles": 0, "fallback_tiles": 0, "overlays": 0, "capture_stopped": None,
                               "layer_tiles": 0})

    def stopped(self):
        """Why no further capture call is started: "deadline" (within DEADLINE_MARGIN_S of
        it), "cancelled" (self.cancel), or None."""
        if self.deadline is not None and time.monotonic() > self.deadline - DEADLINE_MARGIN_S:
            return "deadline"
        if self.cancel is not None and self.cancel():
            return "cancelled"
        return None

    def bands(self, boxes):
        """[(x0, y0, x1, y1)] covering the boxes: boxes sorted by top, merged while the
        gap between them, at the merged width, is below self.merge_px pixels and the band
        stays within BAND_MAX_HEIGHT."""
        out = []
        for x0, y0, x1, y1 in sorted(boxes, key=lambda b: (b[1], b[0])):
            if out:
                bx0, by0, bx1, by1 = out[-1]
                gap_px = max(0, y0 - by1) * (max(bx1, x1) - min(bx0, x0))
                if gap_px < self.merge_px and max(by1, y1) - by0 <= BAND_MAX_HEIGHT:
                    out[-1] = (min(bx0, x0), by0, max(bx1, x1), max(by1, y1))
                    continue
            out.append((x0, y0, x1, y1))
        return out

    def grab(self, boxes):
        from PIL import Image
        t0 = time.monotonic()
        res = {}
        pending = list(boxes)
        if self.method == "viewport":
            try:
                return self.grab_viewport(boxes)
            finally:
                self.stats["capture_ms"] += int((time.monotonic() - t0) * 1000)
        for band in self.bands(boxes):
            bx0, by0, bx1, by1 = band
            png = self.shot(bx0, by0, bx1 - bx0, by1 - by0)
            img = Image.open(io.BytesIO(png)).convert("RGB")
            self.stats["captures"] += 1
            self.stats["captured_px"] += img.width * img.height
            rest = []
            for b in pending:
                if bx0 <= b[0] and by0 <= b[1] and b[2] <= bx1 and b[3] <= by1:
                    res[b] = img.crop((b[0] - bx0, b[1] - by0, b[2] - bx0, b[3] - by0))
                else:
                    rest.append(b)
            pending = rest
            del img
        self.stats["capture_ms"] += int((time.monotonic() - t0) * 1000)
        return res


    def bands_viewport(self, boxes, vw, vh):
        """Bands for the viewport capture: boxes merged while the band stays within one tile
        (vw x vh), since a tile's cost is mostly the call; a box larger than a tile is a band of
        its own, taken in several tiles. Boxes inside the snapshot's viewport are never merged
        with others: they are taken without scrolling, where fixed and sticky elements stand as
        the snapshot saw them."""
        sx0, sy0 = self.at
        inside = lambda b: sx0 <= b[0] and b[2] <= sx0 + vw and sy0 <= b[1] and b[3] <= sy0 + vh
        out = []
        for group in ([b for b in boxes if inside(b)], [b for b in boxes if not inside(b)]):
            start = len(out)
            for x0, y0, x1, y1 in sorted(group, key=lambda b: (b[1], b[0])):
                if len(out) > start:
                    bx0, by0, bx1, by1 = out[-1]
                    nx0, ny0, nx1, ny1 = min(bx0, x0), by0, max(bx1, x1), max(by1, y1)
                    if ny1 - ny0 <= vh and nx1 - nx0 <= vw:
                        out[-1] = (nx0, ny0, nx1, ny1)
                        continue
                out.append((x0, y0, x1, y1))
        return out

    def verify(self, anchor_of, refs, k0):
        """Bitmap owners to check (D-191 R1): anchor_of {box: {anchor}}, refs {anchor:
        (backendNodeId, (x, y, w, h) px at the snapshot, strong)}, k0 the snapshot's LAYOUT_JS."""
        self.anchor_of, self.refs, self.k0 = anchor_of, refs, k0

    def anchors_start(self, boxes):
        """Resolves the anchors of the boxes into the capture's world and fixes the reference
        each one must keep while its boxes are captured: its snapshot box when the live box
        still matches it (always required of a strong anchor: a replaced element or a text
        node, whose live box is the snapshot's), otherwise, for another element, its live box
        if the page's layout key has not changed since the snapshot. Returns {anchor: index}
        and marks the anchors that cannot be verified (self.bad)."""
        st = self.stats
        aids = sorted({a for b in boxes for a in self.anchor_of.get(b, ())})
        st["anchors"] = len(aids)
        if not aids:
            return {}
        objs = []
        for i, a in enumerate(aids):
            why = self.stopped()
            if why:
                objs.extend([None] * (len(aids) - i))
                st["capture_stopped"] = why
                break
            objs.append(self.world.resolve(self.refs[a][0], VERIFY_GROUP))
        m0 = self.world.call(ANCHORS_STASH_JS, objs, VERIFY_GROUP) or []
        from .convert import LAYOUT_JS
        k1 = self.world.run(LAYOUT_JS)
        self.ref = {}
        for i, a in enumerate(aids):
            _, snap_box, strong = self.refs[a]
            m = m0[i] if i < len(m0) else None
            if m and close(m, snap_box):
                self.ref[a] = tuple(snap_box)
            elif not strong and m and k1 == self.k0:
                self.ref[a] = tuple(m)
            else:
                self.bad.add(a)
                self.lost.add(a)
        return {a: i for i, a in enumerate(aids)}

    def tile_check(self, tile, aids, index):
        """Measure the owners and the actual viewport together (D-220). A scroll
        can clip a tile even when every owner kept its document coordinates."""
        todo = [a for a in aids if a not in self.lost]
        rects, x, y, w, h = self.world.run(TILE_CHECK_JS, [index[a] for a in todo])
        self.stats["checks"] += 1
        for a, m in zip(todo, rects, strict=True):
            if not (m and close(m, self.ref[a])):
                self.bad.add(a)
                self.seen.setdefault(a, []).append(m)
        previous, self.at = self.at, (x, y)
        if self.cur is not None and self.at != previous:
            return False
        x0, y0, x1, y1 = tile
        return x <= x0 and x1 <= x + w and y <= y0 and y1 <= y + h

    def relocate(self, moved):
        """The boxes whose owners moved by a translation only (D-192): every owner of the box
        kept its size, was seen at one position only while it was away from its reference,
        and all owners of the box moved by the same offset. Returns {box: translated box}, and
        makes each such owner's reference the position it was seen at: the second pass checks
        it there, before and after its tile, as the first pass did. A page that lays itself
        out differently while scrolled (a title bar that shrinks) keeps its pixels this way;
        an owner that keeps moving is not relocated."""
        out, newref = {}, {}
        for b in moved:
            d = None
            for a in self.anchor_of.get(b, ()):
                ms = self.seen.get(a) if a in self.bad else None
                if a in self.lost or not ms or not ms[-1] or any(not m or not close(m, ms[-1]) for m in ms):
                    d = None
                    break
                m, r = ms[-1], self.ref[a]
                if not (abs(m[2] - r[2]) <= ANCHOR_TOLERANCE_PX and abs(m[3] - r[3]) <= ANCHOR_TOLERANCE_PX):
                    d = None
                    break
                da = (m[0] - r[0], m[1] - r[1])
                if d is None:
                    d = da
                elif abs(da[0] - d[0]) > ANCHOR_TOLERANCE_PX or abs(da[1] - d[1]) > ANCHOR_TOLERANCE_PX:
                    d = None
                    break
                newref[a] = tuple(m)
            if d is None:
                continue
            dx, dy = int(round(d[0])), int(round(d[1]))
            t = (b[0] + dx, b[1] + dy, b[2] + dx, b[3] + dy)
            if t[0] >= 0 and t[1] >= 0 and t[2] <= self.width and t[3] <= self.height:
                out[b] = t
        for b in out:
            for a in self.anchor_of[b]:
                self.ref[a] = newref[a]
                self.bad.discard(a)
                self.seen.pop(a, None)
        return out

    def grab_viewport(self, boxes):
        """C2 with R1: each band in tiles of at most the viewport's size, each taken where the
        page shows it, its owners' boxes checked just before and just after each tile. A box
        whose owner moved, or that the page cannot scroll to, gets no pixels (self.why). The
        page's scroll, its fixed and sticky elements and the capture's world are restored on
        every exit."""
        st = self.stats
        vw, vh = int(self.viewport["width"]), int(self.viewport["height"])
        res = {}
        world = self.world
        st.update({"anchors": 0, "checks": 0, "moved": 0, "unreachable": 0, "relocated": 0})
        self.bad, self.lost, self.seen = set(), set(), {}
        sx0 = sy0 = None
        self.hidden = None
        self.cur, self.layer_at = None, []
        try:
            if self.layer_roots:
                ids = [world.resolve(b, VERIFY_GROUP) if b else None for b in self.layer_roots]
                world.call(LAYER_ROOTS_JS, ids, VERIFY_GROUP)
            info = world.run(OVERLAYS_JS, ["list", None])
            sx0, sy0 = (int(round(v)) for v in info["scroll"])
            over = info["rects"]
            self.layer_at = info.get("layers") or []
            st["overlays"] = len(over)
            self.at = (sx0, sy0)                # the page's scroll now
            index = self.anchors_start(boxes) if self.anchor_of else {}
            # The layers' boxes first, before any tile that scrolls: each layer's boxes at the
            # snapshot's scroll (its own place), the other layers faded (tile()). If the page is not
            # at the scroll the snapshot was taken at, the layers' pixels cannot be taken as they
            # were: placeholders. Then the document's boxes, every layer faded.
            drift = self.snapshot_scroll is not None and any(
                abs(a - b) > SCROLL_TOLERANCE_PX for a, b in zip(info["scroll"], self.snapshot_scroll))
            for slot in sorted({b.layer for b in boxes if isinstance(b, LBox)}):
                group = [b for b in boxes if isinstance(b, LBox) and b.layer == slot]
                if drift:
                    for b in group:
                        self.why[b] = "unreachable"
                        st["unreachable"] += 1
                    continue
                if st["capture_stopped"]:
                    break
                self.cur = slot
                try:
                    self.grab_pass(group, res, sx0, sy0, vw, vh, over, index)
                finally:
                    self.cur = None
            plain = [b for b in boxes if not isinstance(b, LBox)]
            moved = self.grab_pass(plain, res, sx0, sy0, vw, vh, over, index)
            # Second pass (D-192): owners that only moved, captured where they are now,
            # checked there as in the first pass. What still fails is a placeholder.
            moves = self.relocate(moved) if moved and not st["capture_stopped"] else {}
            if moves:
                first, why = self.anchor_of, self.why
                self.anchor_of, self.why = {t: first[b] for b, t in moves.items()}, {}
                got = {}
                try:
                    self.grab_pass(list(moves.values()), got, sx0, sy0, vw, vh, over, index)
                finally:
                    second, self.anchor_of, self.why = self.why, first, why
                for b, t in moves.items():
                    if t in got:
                        res[b] = got[t]
                        self.why.pop(b, None)
                        st["relocated"] += 1
                    elif t in second:           # moved again, or unreachable now
                        self.why[b] = second[t]
                for k in ("moved", "unreachable"):
                    st[k] = sum(1 for w in self.why.values() if w == k)
        finally:
            for f in (lambda: world.run(OVERLAYS_JS, ["end", None]),
                      lambda: world.run(LAYER_ROOTS_END_JS),
                      lambda: sx0 is not None and world.run(SCROLL_JS, [sx0, sy0]),
                      lambda: world.run(ANCHORS_END_JS),
                      lambda: world.release(VERIFY_GROUP)):
                try:
                    f()
                except Exception:
                    pass
        return res

    def grab_pass(self, boxes, res, sx0, sy0, vw, vh, over, index):
        """One pass of grab_viewport over boxes: pixels into res; returns the boxes whose
        owners moved (also in self.why)."""
        from PIL import Image
        st = self.stats
        pending = list(boxes)
        moved = []
        for band in self.bands_viewport(boxes, vw, vh):
            if st["capture_stopped"]:
                break
            bx0, by0, bx1, by1 = band
            inband = [b for b in pending if bx0 <= b[0] and by0 <= b[1] and b[2] <= bx1 and b[3] <= by1]
            aids = sorted({a for b in inband for a in self.anchor_of.get(b, ())})
            canvas = Image.new("RGB", (bx1 - bx0, by1 - by0))
            done_y = by0                    # rows of tiles taken so far reach down to here
            unreachable = False
            for ty in range(by0, by1, vh):
                row = True
                for tx in range(bx0, bx1, vw):
                    tile = (tx, ty, min(bx1, tx + vw), min(by1, ty + vh))
                    img = None
                    if not st["capture_stopped"]:
                        img, self.hidden = self.tile(tile, sx0, sy0, vw, vh, over, self.hidden, aids, index)
                    if img is None or img == "unreachable":
                        unreachable = img == "unreachable"
                        row = False
                        break
                    canvas.paste(img, (tile[0] - bx0, tile[1] - by0))
                    del img
                if not row:
                    break
                done_y = min(by1, ty + vh)
            rest = []
            for b in pending:               # what lies in the rows taken (all of it, or up to a stop)
                if b not in inband:
                    rest.append(b)
                elif b[3] <= done_y:
                    if self.anchor_of.get(b, set()) & self.bad:
                        self.why[b] = "moved"
                        st["moved"] += 1
                        moved.append(b)
                    else:
                        res[b] = canvas.crop((b[0] - bx0, b[1] - by0, b[2] - bx0, b[3] - by0))
                elif unreachable:
                    self.why[b] = "unreachable"
                    st["unreachable"] += 1
                else:
                    rest.append(b)
            pending = rest
            if done_y > by0:
                st["captures"] += 1
                st["captured_px"] += canvas.width * (done_y - by0)
            del canvas
        return moved

    def tile(self, tile, sx0, sy0, vw, vh, over, hidden, aids=(), index=None):
        """The pixels of one tile (x0, y0, x1, y1); None when the capture has stopped,
        "unreachable" when the page cannot scroll there (never captured beyond the viewport: that
        call's cost grows with the page, D-190 A1-04). Returns (image, indices of the overlays now
        faded). The anchors aids are measured just before and just after the capture."""
        from PIL import Image
        st = self.stats
        why = self.stopped()
        if why:
            st["capture_stopped"] = why
            return None, hidden
        x0, y0, x1, y1 = tile
        t0 = time.monotonic()
        # the layers' roots: a layer's own tiles show it (and fade the other layers); the
        # document's tiles never show any, so that no crop of the document holds a layer's pixels
        faded = sorted(i for k, i in enumerate(self.layer_at) if i >= 0 and k != self.cur)
        if sx0 <= x0 and x1 <= sx0 + vw and sy0 <= y0 and y1 <= sy0 + vh:
            target, want = (sx0, sy0), tuple(faded)     # shown as at the snapshot, the layers apart
        else:
            target = (x0, y0)
            want = tuple(sorted(set(faded) | {i for i, r in enumerate(over)
                                              if not (r[0] < x1 and x0 < r[2] and r[1] < y1 and y0 < r[3])}))
        if self.cur is not None:
            st["layer_tiles"] += 1
        if self.cur is not None and target != self.at:      # a layer's pixels only where the snapshot had them
            st["fallback_tiles"] += 1
            return "unreachable", hidden
        if target != self.at:
            self.at = tuple(int(round(v)) for v in self.world.run(SCROLL_JS, list(target)))
        ax, ay = self.at
        if not (ax <= x0 and x1 <= ax + vw and ay <= y0 and y1 <= ay + vh):
            st["fallback_tiles"] += 1
            return "unreachable", hidden
        if want != hidden:
            self.world.run(OVERLAYS_JS, ["hide", list(want)])
            hidden = want
        if not self.tile_check(tile, aids, index):
            st["fallback_tiles"] += 1
            return "unreachable", hidden
        import base64
        r = self.cdp.send("Page.captureScreenshot", {
            "format": "png", "captureBeyondViewport": False,
            "clip": {"x": x0, "y": y0, "width": x1 - x0, "height": y1 - y0, "scale": 1}})
        png = base64.b64decode(r["data"])
        covered = self.tile_check(tile, aids, index)
        st["tiles"] += 1
        if time.monotonic() - t0 > SLOW_CAPTURE_S:
            st["capture_stopped"] = "slow"
        if not covered:
            st["fallback_tiles"] += 1
            return "unreachable", hidden
        img = Image.open(io.BytesIO(png)).convert("RGB")
        if img.size != (x1 - x0, y1 - y0):
            img = img.resize((x1 - x0, y1 - y0))
        return img, hidden

    def shot_beyond(self, x, y, w, h):
        import base64
        r = self.cdp.send("Page.captureScreenshot", {
            "format": "png", "captureBeyondViewport": True,
            "clip": {"x": x, "y": y, "width": w, "height": h, "scale": 1}})
        return base64.b64decode(r["data"])

    def shot(self, x, y, w, h):
        if self.method == "cdp":
            import base64
            r = self.cdp.send("Page.captureScreenshot", {
                "format": "png", "captureBeyondViewport": True,
                "clip": {"x": x, "y": y, "width": w, "height": h, "scale": 1}})
            return base64.b64decode(r["data"])
        return self.page.screenshot(full_page=True, type="png", animations="disabled", caret="hide",
                                    clip={"x": x, "y": y, "width": w, "height": h})


class Bitmaps:
    def __init__(self, source, policy, limits, store, page_area=None, viewport=None, natural=None,
                 strategy=None):
        self.source, self.policy, self.limits, self.store = source, policy, limits, store
        self.strategy = strategy    # imgresize.Strategy of the session (D6.2) or None
        self.page_area = page_area
        # Log-only inputs (D6 P0): the client's drawing area {"width", "height"} and the
        # elements' intrinsic sizes [[x, y, w, h, natural_w, natural_h, tag], ...] (convert.NATURAL_JS)
        self.viewport = viewport
        self.natural = {}
        for e in natural or ():
            self.natural.setdefault((e[0], e[1]), []).append(e)
        self.requests = []          # (top, left, seq, kind, box, over_page_share, target)
        self.unloaded = set()       # boxes of images not loaded at the capture (C1)
        self.anchor_of, self.refs = {}, {}  # bitmap owners to verify (R1)
        self.k0 = None              # the snapshot's LAYOUT_JS (R1)
        self.images = {}            # key -> imgplan.ImageIn, in planner order
        self.kinds = {}             # key -> kind of the first request that made it
        self.stats = {"bitmaps": 0, "bitmap_kinds": {}, "bitmap_reused": 0, "bitmap_refused": 0,
                      "bitmap_bytes": 0, "not_captured": {}, "not_verified": {}, "capture_failed": 0,
                      "boxes": [], "boxes_dropped": 0}
        self.frames_asked, self.frame_px = 0, 0     # frame boxes asked for (D-212)
        self.flat_keys = set()      # D3: content keys of captured bitmaps whose pixels are one colour

    def request(self, kind, x, y, w, h, clip, target, unavailable=False, owner=None, layer=None):
        """Asks for the page's pixels of box (x, y, w, h) px, cut by clip. target receives
        the DRAW_IMAGE object at resolve(), or None for a glyph that could not be captured.
        False: no image is made for it (no source, an invalid box, or MAX_PAGE_SHARE
        for a fallback other than <img>). unavailable: an image that was not loaded at the
        capture (convert.UNLOADED_ATTR, D-191 C1): an UNAVAILABLE placeholder, never a crop.
        owner: (anchor, backendNodeId, (x, y, w, h) px in the snapshot, strong), the node whose
        box this is, verified while it is captured (D-191 R1). layer: the slot of the viewport-fixed
        layer the box belongs to (its coordinates are still the snapshot's, in document space), or
        None: the box is then an LBox, a key of its own, whose pixels are taken with that layer shown."""
        if self.source is None:
            return False
        box = self.pixel_box(x, y, w, h, clip)
        if box is None:
            return False
        if layer is not None:
            box = LBox(box, layer)
        if unavailable:
            self.unloaded.add(box)
        x0, y0, x1, y1 = box
        # D-230: frames are bounded by FRAME_MAX and FRAME_PX_MAX (and the client's limits), not by
        # their share of the page: a frame larger than half a small page is still one element's box
        over_page_share = bool(kind != "frame" and self.page_area
                               and (x1 - x0) * (y1 - y0) > MAX_PAGE_SHARE * self.page_area)
        if over_page_share:
            self.stats["bitmap_refused"] += 1
            if kind != "img":
                return False
        if kind == "frame":
            self.frames_asked += 1
            self.frame_px += (x1 - x0) * (y1 - y0)
            if self.frames_asked > FRAME_MAX or self.frame_px > FRAME_PX_MAX:
                self.unloaded.add(box)          # past the frame cap: a placeholder, never a crop
                self.stats["frames_over_cap"] = self.stats.get("frames_over_cap", 0) + 1
        self.requests.append((y0, x0, len(self.requests), kind, box, over_page_share, target))
        if owner is not None:
            aid, bid, ref, strong = owner
            self.anchor_of.setdefault(box, set()).add(aid)
            self.refs[aid] = (bid, ref, strong)
        return True

    def pixel_box(self, x, y, w, h, clip):
        # Chromium paints replaced content snapped to whole pixels: round both edges
        x0, y0 = max(0, round(x)), max(0, round(y))
        x1, y1 = min(self.source.width, round(x + w)), min(self.source.height, round(y + h))
        if clip is not None:
            x0, y0 = max(x0, round(clip[0])), max(y0, round(clip[1]))
            x1 = min(x1, round(clip[0] + clip[2]))
            y1 = min(y1, round(clip[1] + clip[3]))
        if x1 - x0 < 1 or y1 - y0 < 1 or x1 - x0 > MAX_DIM or y1 - y0 > MAX_DIM:
            return None
        return x0, y0, x1, y1

    def natural_of(self, box):
        """[natural_w, natural_h, tag] of the element whose box starts at this box's corner and
        has its width (within a pixel; a clipped box has none), or None. Log only."""
        x0, y0, x1, y1 = box
        for e in self.natural.get((x0, y0), ()):
            if abs(e[2] - (x1 - x0)) <= 1 and abs(e[3] - (y1 - y0)) <= 1:
                return [e[4], e[5], e[6]]
        return None

    def log_box(self, kind, box, why, key, over_page_share):
        """One entry of stats["boxes"] (D6 P0): what was asked for and what became of it.
        Bounded: past BOX_LOG_MAX entries only the count is kept."""
        st = self.stats
        x0, y0, x1, y1 = box
        w, h = x1 - x0, y1 - y0
        vp = self.viewport
        if vp:
            vw, vh = vp.get("width", 0), vp.get("height", 0)
            iw, ih = max(0, min(x1, vw) - x0), max(0, min(y1, vh) - y0)
            if iw and ih and kind != "glyph":
                st["vp_images"] = st.get("vp_images", 0) + 1
                st["vp_px"] = st.get("vp_px", 0) + iw * ih
        if kind != "glyph":
            st["box_px"] = st.get("box_px", 0) + w * h
        if len(st["boxes"]) >= BOX_LOG_MAX:
            st["boxes_dropped"] += 1
            return
        st["boxes"].append({"kind": kind, "box": [x0, y0, x1, y1], "w": w, "h": h,
                            "key": key[3][:12] if isinstance(key, tuple) and len(key) == 4 else None,
                            "reason": G.REASONS[why] if why is not None else None,
                            "page_share": over_page_share, "natural": self.natural_of(box)})

    def adapt(self, strat, boxes, pixels, kinds_of, limits, reason):
        """D6.2: the crops of `boxes` become images, some of them reduced (the drawn box is the
        original one; the client stretches, IMAGE_STRETCH having been negotiated). Returns
        {box: content key of the image sent}. A box admitted only to be reduced, whose crop cannot
        be (not a photograph, or the fidelity floor), gets the reason it would have had and is
        not encoded. Server cost is added to stats["resize"]."""
        st, fmt = self.stats, self.policy.fmt
        per = None if self.limits is None else self.limits.per_image
        before = dict(strat.stats)
        held, box_key, rects, res_k = {}, {}, {}, {}
        for b in boxes:
            img = pixels.pop(b, None)
            if img is None:
                continue
            k = pixel_key(img)
            held.setdefault(k, img)
            box_key[b] = k
            rects.setdefault(k, []).append(b)
            res_k[k] = res_k.get(k, True) and kinds_of[b] <= RESIZABLE_KINDS
        forced = {}
        for b in boxes:
            if b not in limits.conditional or b not in box_key:
                continue
            k = box_key[b]
            why_c, f_min = limits.conditional[b]
            f = strat.admit_factor(k, held[k], fmt, per, f_min) if res_k[k] else None
            if f is None:
                reason[b] = why_c
                del box_key[b]
                rects[k].remove(b)
                if not rects[k]:
                    del held[k], rects[k]
            else:
                forced[k] = max(forced.get(k, 1.0), f)
        why = {k: "admission" for k in forced}
        plan = {k: {"img": held[k], "rects": rects[k], "resizable": res_k[k]} for k in held}
        vh = (self.viewport or {}).get("height") or 768
        factors = strat.plan_performance(plan, vh, floor=forced)
        for k in factors:
            why.setdefault(k, "performance")
        slots = {}
        for k, img in held.items():
            f = factors.get(k, 1.0)
            cur = strat.reduce(img, f) if f > 1.0 else img
            ckey = pixel_key(cur) if f > 1.0 else k
            slots[k] = {"img": cur, "orig": img, "f": f, "key": ckey, "cand": self.store.pixel(ckey, cur),
                        "resizable": res_k[k]}
            if not res_k[k]:
                slots[k]["orig"] = None
                slots[k]["img"] = None
        held.clear()                # only the slots of resizable images keep their crops now
        plan = None
        encoded = {s["key"] for s in slots.values()}

        def encode(red):
            ckey = pixel_key(red)
            encoded.add(ckey)
            return ckey, self.store.pixel(ckey, red)
        n = strat.fit(slots, self.limits, fmt, encode)
        rs = st.setdefault("resize", {"images": 0, "px_in": 0, "px_out": 0, "availability": 0,
                                      "performance": 0, "admission": 0})
        made = {}
        for b in boxes:
            k = box_key.get(b)
            if k is None:
                continue
            s = slots[k]
            made[b] = s["key"]
            if s["key"] not in self.images:
                c = s["cand"]
                self.images[s["key"]] = G.ImageIn(s["key"], c)
                st["bitmap_bytes"] += c.stored_bytes
                if s["f"] > 1.0:
                    w, h = s["orig"].size
                    rw, rh = s["img"].size
                    cause = why.get(k, "availability")
                    if c.resized is None:
                        c.resized = {"factor": s["f"], "orig": [w, h], "why": cause,
                                     "ssim": (strat.fid.get(k) or {}).get(s["f"])}
                    rs["images"] += 1
                    rs[cause] += 1
                    rs["px_in"] += w * h
                    rs["px_out"] += rw * rh
        for ckey in encoded - set(made.values()):    # replaced by a smaller image: not pinned with the page
            self.store.unpin(ckey)
        rs["fit_steps"] = rs.get("fit_steps", 0) + n
        for name, v in strat.stats.items():
            if isinstance(v, (int, float)) and not isinstance(v, bool):
                d = v - before.get(name, 0)
                if d:
                    rs[name] = round(rs.get(name, 0) + d, 3)
        return made

    def resolve(self):
        """Captures and encodes the admitted boxes in planner order and calls each request's
        target; returns {key: imgplan.ImageIn} in planner order."""
        from .convert import P
        st = self.stats
        # glyphs first, then content images, frames, and background images last (D-223)
        reqs = sorted(self.requests, key=lambda r: (r[3] != "glyph", r[3] == "background", r[3] == "frame",
                                                    r[0], r[1], r[2]))
        limits = CaptureLimits(self.limits, self.policy.fmt)
        strat = self.strategy if self.strategy is not None and self.strategy.active else None
        kinds_of = {}
        for r in reqs:
            kinds_of.setdefault(r[4], set()).add(r[3])
        reason, order = {}, []
        for _, _, _, _, box, over_page_share, _ in reqs:
            if box not in reason:
                if box in self.unloaded:
                    reason[box] = G.UNAVAILABLE
                    st["unloaded"] = st.get("unloaded", 0) + 1
                elif over_page_share and limits.room != 0:
                    reason[box] = G.UNAVAILABLE
                else:  # C1 takes precedence when the client has no image room.
                    reason[box] = limits.admit(box, box[2] - box[0], box[3] - box[1],
                                               shrink=strat is not None and kinds_of[box] <= RESIZABLE_KINDS)
                order.append(box)
        boxes = [b for b in order if reason[b] is None]
        if boxes and hasattr(self.source, "verify"):
            self.source.verify(self.anchor_of, self.refs, self.k0)
        pixels = self.source.grab(set(boxes)) if boxes else {}
        t_flat = time.perf_counter()
        flat_boxes = {b for b, img in pixels.items() if img is not None and is_flat(img)}
        st["flat_checked"] = sum(1 for img in pixels.values() if img is not None)
        t_flat = time.perf_counter() - t_flat
        why_lost = getattr(self.source, "why", {})
        made = {}                   # box -> content key
        if strat is not None and pixels:
            made = self.adapt(strat, boxes, pixels, kinds_of, limits, reason)
            boxes = ()
        for b in boxes:             # one crop at a time, in planner order (D-137 U7)
            img = pixels.pop(b, None)
            if img is None:
                continue
            key = pixel_key(img)
            made[b] = key
            if key not in self.images:
                c = self.store.pixel(key, img)
                self.images[key] = G.ImageIn(key, c)
                st["bitmap_bytes"] += c.stored_bytes
            del img
        self.flat_keys = {made[b] for b in flat_boxes if b in made}
        st["flat_ms"] = round(t_flat * 1000, 1)
        for _, _, _, kind, box, _, target in reqs:
            x0, y0, x1, y1 = box
            glyph = kind == "glyph"
            key = made.get(box)
            if key is None:
                why = reason[box]
                if why is None:                     # captured nothing: the source failed,
                    lost = why_lost.get(box)        # or verified it was not as the snapshot (R1)
                    if lost:
                        st["not_verified"][lost] = st["not_verified"].get(lost, 0) + 1
                    else:
                        st["capture_failed"] += 1
                    if glyph:
                        target(None)                # "?" in the text (D-137 U5)
                        continue
                    why = G.UNAVAILABLE
                name = G.REASONS[why]
                if kind == "background":            # decorative: refused or lost, nothing is drawn (D-223)
                    rf = st.setdefault("bg_refused", {})
                    rf[name] = rf.get(name, 0) + 1
                    self.log_box(kind, box, why, None, over_page_share)
                    target(None)
                    continue
                st["not_captured"][name] = st["not_captured"].get(name, 0) + 1
                self.log_box(kind, box, why, None, over_page_share)
                key = ("box", why) + box
                if key not in self.images:
                    self.images[key] = G.ImageIn(key, None, glyph, why)
            else:
                self.log_box(kind, box, None, key, over_page_share)
                im = self.images[key]
                if self.kinds.get(key) is None:
                    self.kinds[key] = kind
                else:
                    st["bitmap_reused"] += 1
                if glyph:
                    im.glyph = True
                st["bitmaps"] += 1
                st["bitmap_kinds"][kind] = st["bitmap_kinds"].get(kind, 0) + 1
            target({"op": P().DRAW_IMAGE, "image_id": key, "dest": (x0 * 64, y0 * 64, (x1 - x0) * 64,
                                                                    (y1 - y0) * 64)})
        frames = {}
        for _, _, _, kind, box, _, _ in reqs:
            if kind == "frame":
                k = "shown" if box in made else G.REASONS[reason[box] if reason[box] is not None else G.UNAVAILABLE]
                frames[k] = frames.get(k, 0) + 1
        st["frame_bitmaps"] = frames
        st["images"] = sum(1 for im in self.images.values() if im.candidate is not None)
        st["capture_limits"] = limits.stats
        st.update(self.source.stats if self.source else {})
        return self.images
