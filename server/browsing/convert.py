"""From a loaded Chromium page to a protocol Page (milestone 2 phase 1, D-091).

capture() runs in the browser: it maps fonts to Liberation (with kerning and ligatures
off), waits for fonts, takes a DOMSnapshot with computed styles and paint order, and,
when the page has images, a full-page screenshot. to_page() is pure: it turns that
capture into a Page for one client (its faces, pixel format and palette), so it can be
tested from a stored capture.

Objects produced:
- RECT for background colors and borders of elements (border-radius, shadows, gradients,
  background images and masked colors, as in icon fonts made with mask-image, are not
  drawn);
- TEXT for each text box, in windows-1252 (other characters become "?", counted), with
  advances from the Liberation font files under the fxpos model (M2 text validation);
- DRAW_IMAGE for <img>, <svg>, <canvas> and <video> boxes, and for small masked icons
  and single lines of text in fonts the mapping left alone (icon fonts), cropped from the screenshot by the selective bitmap fallback
  (browsing/bitmaps.py, D-096), within the capture limits of D-137 U6. The descendants of a
  replaced element (the shapes and <text> of an inline SVG) are not converted;
- INTERACTIVE_REGION for links (kind LINK) and, with INTERACTION (feature 13, D-194), for
  buttons, text fields, checkboxes and radio buttons, elements with an ARIA button or
  selection role (browsing/roles.py, D-215) and elements with cursor: pointer
  (interactive_kind()), with a target_node per element that stays the same within one page
  load (Converter.targets); the pixels of form controls are then bitmaps of kind "control",
  so that values, checkmarks and the browser's password masking are shown as the browser
  draws them. A password field's value is never put into a region, a text or a log.
Overflow clipping of ancestors becomes the object's clip rectangle; elements made
invisible by visibility or opacity 0 are skipped. Partially transparent colors are
blended over white.
"""
import functools
import io
import math
import re
import secrets
import time
import zlib
from urllib.parse import quote, urljoin, urlsplit, urlunsplit

from .chars import classify, glyph_spans
from .fonts import client_face, size_key
from .roles import aria_true, role_kind, role_of

STYLE_PROPS = [
    "font-family", "font-size", "font-weight", "font-style", "letter-spacing", "word-spacing",
    "text-transform", "text-align", "color", "background-color", "visibility", "opacity",
    "overflow-x", "overflow-y", "text-decoration-line", "white-space",
    "mask-image", "-webkit-mask-image", "display", "position", "pointer-events",
    "border-top-width", "border-right-width", "border-bottom-width", "border-left-width",
    "border-top-style", "border-right-style", "border-bottom-style", "border-left-style",
    "border-top-color", "border-right-color", "border-bottom-color", "border-left-color",
    "clip",
    "-webkit-text-fill-color", "-webkit-text-stroke-width", "-webkit-text-stroke-color",
    "text-shadow", "background-clip", "background-image", "white-space-collapse", "cursor",
    "transition-duration", "animation-name",        # flat-bitmap diagnostic only (D3)
    "background-attachment",                        # background bitmaps (D-223)
]
PRESERVED = {"preserve", "preserve-spaces", "break-spaces"}     # white-space-collapse values
                                                                # that keep spaces and tabs
# the properties whose values are colours, and text-shadow, whose value starts with one
COLOR_PROPS = ["color", "background-color", "border-top-color", "border-right-color",
               "border-bottom-color", "border-left-color", "-webkit-text-fill-color",
               "-webkit-text-stroke-color"]
S = {p: i for i, p in enumerate(STYLE_PROPS)}
REPLACED = {"IMG", "SVG", "CANVAS", "VIDEO"}
# Background-image census (diagnostic D2, log only): the element names counted by name; any
# other element is "other", any other pseudo-element "other pseudo" (a fixed, bounded set)
BG_NAMES = ("DIV", "SPAN", "A", "BUTTON", "LABEL", "LI", "SECTION", "HTML", "BODY", "INPUT",
            "::before", "::after")
BG_SPECIAL = re.compile(r"""["'(),\\]""")
# Background bitmaps (D-223): a bare box with a background image is drawn from Chromium's
# pixels; at most BG_MAX of them and BG_PX_MAX pixels per document, planned after every other
# bitmap, never a placeholder. BACKGROUNDS False turns them off (tests and measurements).
BACKGROUNDS = True
BG_MAX = 256
BG_PX_MAX = 1_500_000
BG_MIN_PX = 4               # px on each side, after clipping
BG_CELL = 128               # px: the cells of the overlap index
BG_FILL = True              # D-224: gradient fills for legibility (False: off, tests and measurements)
BG_FILL_ADEQUATE = 4.5      # D-224: a contrast ratio kept as it is (WCAG 2 AA, normal text)
BG_FILL_GAIN = 0.5          # D-224: the least gain in the worst contrast ratio for a fill to be used
BG_COLOR_FN = re.compile(r"\b(?:color|lab|lch|oklab|oklch|hsla?|hwb|color-mix|light-dark)\(", re.I)
BG_RGB = re.compile(r"rgba?\(([^()]*)\)")
BG_NEW_BANDS = 4            # viewport heights of the page that only background bitmaps would make
                            # the capture visit, at most (each costs a screenshot tile or more)


def bg_layer_kind(layer):
    """The kind of one computed background-image layer: "url", "image-set", "gradient",
    "other" (cross-fade(), paint(), element() and the like), or None for none."""
    s = layer.strip()
    p = s.find("(")
    name = (s[:p] if p >= 0 else s).strip().lower()
    if p < 0:
        return None if name in ("", "none") else "other"
    if name == "url":
        return "url"
    if name in ("image-set", "-webkit-image-set"):
        return "image-set"
    if name.endswith("gradient"):       # linear-, radial-, conic-, repeating-*, -webkit-*
        return "gradient"
    return "other"


def bg_layers(value):
    """The kinds of the layers of a computed background-image value, in order (() for none).
    Commas split layers only outside parentheses and quoted strings; quoted strings (a data:
    URL can be long) are skipped with str.find, so the cost follows the punctuation outside
    them, not the length of the URL."""
    if not value or value == "none":
        return ()
    kinds, depth, start, i, n = [], 0, 0, 0, len(value)
    while True:
        m = BG_SPECIAL.search(value, i)
        if m is None:
            break
        c, i = m.group(), m.end()
        if c in "\"'":
            j = i
            while True:
                j = value.find(c, j)
                if j < 0:
                    j = n
                    break
                k, bs = j - 1, 0
                while k >= i and value[k] == "\\":
                    bs, k = bs + 1, k - 1
                if bs % 2 == 0:
                    break
                j += 1
            i = j + 1
        elif c == "\\":
            i += 1
        elif c == "(":
            depth += 1
        elif c == ")":
            depth = max(0, depth - 1)
        elif depth == 0:                # a comma between layers
            kinds.append(bg_layer_kind(value[start:m.start()]))
            start = i
    kinds.append(bg_layer_kind(value[start:]))
    return tuple(k for k in kinds if k)


def gradient_stops(value):
    """The colour stops (r, g, b, a) of a computed value holding one gradient, or None when a
    colour is not written as rgb() or rgba() (another colour space: not approximated)."""
    if BG_COLOR_FN.search(value):
        return None
    out = []
    for m in BG_RGB.finditer(value):
        parts = [p.strip() for p in m.group(1).replace("/", ",").split(",")]
        try:
            r, g, b = (float(v) for v in parts[:3])
            a = float(parts[3]) if len(parts) > 3 else 1.0
        except ValueError:
            return None
        out.append((r, g, b, max(0.0, min(1.0, a))))
    return out or None


def luminance(c):
    """WCAG 2 relative luminance of an sRGB colour (0-255 channels)."""
    def lin(v):
        v /= 255.0
        return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4
    return 0.2126 * lin(c[0]) + 0.7152 * lin(c[1]) + 0.0722 * lin(c[2])


def contrast(a, b):
    la, lb = luminance(a), luminance(b)
    return (max(la, lb) + 0.05) / (min(la, lb) + 0.05)
# Elements that show another document or a plugin (D-212). Never an interactive region: a click
# there would act inside the frame, which no decision allows yet (D-191, D-193). The frame
# elements among them may be shown as bitmaps of Chromium's pixels (kind "frame"), when the
# session's frame setting and the per-frame decision (Converter.frame_decision) say so.
FRAME_HOSTS = {"IFRAME", "FRAME", "OBJECT", "EMBED"}
FRAME_ELEMENTS = {"IFRAME", "FRAME"}
FRAMES_MODES = ("off", "show")
FRAME_LOG_MAX = 20                # log only: the most frame elements listed per document
# Interactive regions (PROTOCOL.md 9.5; D9-INTERACTION 3.2, 3.7)
LINK, BUTTON, TEXT_INPUT, CHECKBOX = 1, 2, 3, 4
REMOTE_CLICK, TEXT_ENTRY = 1, 2
RF_SUBMIT = 1                                   # BUTTON
RF_CHECKED, RF_RADIO = 1, 2                     # CHECKBOX
RF_MULTILINE, RF_PASSWORD, RF_TRUNCATED, RF_LOSSY = 1, 2, 4, 8     # TEXT_INPUT
TEXT_TYPES = {"text", "search", "email", "url", "tel", "number", "password"}
BUTTON_TYPES = {"submit", "button", "reset", "image"}
INPUT_TYPES = TEXT_TYPES | BUTTON_TYPES | {"hidden", "checkbox", "radio", "file", "color", "date",
                                           "datetime-local", "month", "week", "time", "range"}
CONTROLS = {"INPUT", "TEXTAREA", "SELECT", "BUTTON"}
RUNS_MAX = 32                     # x ranges kept per fixed root for the paint test
LAYER_REASONS = ("ancestry", "topLayer", "paint", "pointer", "offscreen", "cap", "shadow", "empty", "source",
                 "marker")
REGION_TEXT_MAX = 1024
REGION_VALUES_MAX = 16384
MAX_CONTROL_REGIONS = 512         # elements other than links, per document, in document order
# D-225: HTML label activation. The labelable elements (HTML 4.10.2; form-associated custom
# elements are not recognised: such a label has no region), and the nodes of a label's subtree
# read for its first labelable descendant, at most (more: no region, counted).
LABELABLE = {"BUTTON", "INPUT", "METER", "OUTPUT", "PROGRESS", "SELECT", "TEXTAREA"}
LABEL_SCAN_MAX = 256
TINY_CONTROL_PX = 4               # a control box of at most this many px2 counts as invisible (log only)


def input_type(value):
    """The type of an <input> from its attribute, as HTML resolves it (unknown: text)."""
    t = (value if value is not None else "text").strip().lower()
    return t if t in INPUT_TYPES else "text"


def value_key(value):
    """The identity of a field's whole value (PROTOCOL.md 10.12 step 2): its length and the
    CRC-32 of its UTF-16 code units, as INTERACT_JS computes them in the page. Not a
    secret and never sent; only compared."""
    return [len(value), zlib.crc32(value.encode("utf-16-le", "surrogatepass"))]


def field_text(value, multiline, room):
    """(bytes, flags) for a TEXT_INPUT value in windows-1252 (9.5): characters it cannot
    represent become "?", other control characters a space (LOSSY); line breaks are CR LF,
    and only for MULTILINE; at most min(1024, room) bytes, cut before a CR LF pair is split
    (TRUNCATED)."""
    flags, out = 0, bytearray()
    v = value.replace("\r\n", "\n").replace("\r", "\n")
    for ch in v:
        if ch == "\n":
            if multiline:
                out += b"\r\n"
                continue
            ch, flags = " ", flags | RF_LOSSY
        c = ord(ch)
        if c < 0x20 or 0x7F <= c <= 0x9F:
            out.append(0x20)
            flags |= RF_LOSSY
            continue
        try:
            b = ch.encode("cp1252")
        except UnicodeEncodeError:
            b, flags = b"?", flags | RF_LOSSY
        out += b
    cap = max(0, min(REGION_TEXT_MAX, room))
    if len(out) > cap:
        out = out[:cap]
        if out.endswith(b"\r"):
            out = out[:-1]
        flags |= RF_TRUNCATED
    return bytes(out), flags


ICON_MAX = 48                     # px: masked boxes up to this size, and text lines in unmapped
                                  # fonts up to this height, become bitmaps


def is_replaced(name):
    """DOMSnapshot gives HTML element names in upper case and SVG ones as written
    ("svg"), so the comparison ignores case."""
    return name.upper() in REPLACED
HTML_WS = " \t\n\r\f"            # white space in HTML; U+00A0 and U+2009 are not
WS_RUN = re.compile("[ \t\n\r\f]+")


def spans(idx):
    """[(first, last)] of the runs of consecutive numbers in the sorted list idx."""
    out = []
    for i in idx:
        if out and out[-1][1] == i - 1:
            out[-1] = (out[-1][0], i)
        else:
            out.append((i, i))
    return out


SCREENSHOT_MAX_HEIGHT = 16000     # px of the page captured for images
WHITE = (255, 255, 255)
MAP_FONTS_BUDGET_MS = 5000   # reading the page's fonts (MAP_FONTS_JS), at most
FONTS_READY_MS = 2500        # document.fonts.ready, at most
# The layout the bitmaps depend on: the document's size, and the position and size of
# every replaced element (the boxes bitmaps are cut from). Taken just before the layout
# snapshot and again after the bitmaps were captured (worker.py): a difference means the
# page moved in between (a late web font, a lazy image, a script), and the bitmaps may
# not match the snapshot. Transforms count (an element moved by a transform moves its
# pixels too).
LAYOUT_JS = r"""() => {
  const d = document.documentElement, sx = scrollX, sy = scrollY;
  let h = 0, n = 0;
  const add = (v) => { h = (Math.imul(h, 31) + Math.round(v)) | 0; };
  for (const e of document.querySelectorAll('img,svg,canvas,video,picture,iframe,embed,object,input,textarea,select')) {
    const r = e.getBoundingClientRect();
    if (!r.width || !r.height) continue;
    n++; add(r.left + sx); add(r.top + sy); add(r.width); add(r.height);
  }
  return [d.scrollWidth, d.scrollHeight, n, h];
}"""
# Log only (D6 P0): the intrinsic size of each img, video and canvas, beside its rendered box, in
# document coordinates: [x, y, w, h, natural_w, natural_h, tag]. No URLs are read.
NATURAL_JS = r"""() => {
  const sx = scrollX, sy = scrollY, out = [];
  for (const e of document.querySelectorAll('img,video,canvas')) {
    const r = e.getBoundingClientRect();
    if (!r.width || !r.height) continue;
    const t = e.tagName;
    const nw = t === 'IMG' ? e.naturalWidth : t === 'VIDEO' ? e.videoWidth : e.width;
    const nh = t === 'IMG' ? e.naturalHeight : t === 'VIDEO' ? e.videoHeight : e.height;
    out.push([Math.round(r.left + sx), Math.round(r.top + sy), Math.round(r.width),
              Math.round(r.height), nw | 0, nh | 0, t[0]]);
    if (out.length >= 2000) break;
  }
  return out;
}"""
FONTS_READY_JS = """(ms) => Promise.race([document.fonts.ready.then(() => 'ready'),
  new Promise(r => setTimeout(() => r('timeout'), ms))])"""

# Element styles are reached through the browser's own accessors, never through the element's
# properties: a page may redefine `style` on its elements (YouTube's yt-attributed-string returns a
# Symbol, G10 A1-05) or name a form control "style". Each element is guarded on its own, so an
# element whose style cannot be set is skipped and counted, and the capture goes on (D-191, C3).
NATIVE_STYLE_JS = r"""
  const SW_STYLE = (() => {
    const get = [];
    for (const C of [self.HTMLElement, self.SVGElement, self.MathMLElement]) {
      const d = C && Object.getOwnPropertyDescriptor(C.prototype, 'style');
      if (d && d.get) get.push(d.get);
    }
    const set = CSSStyleDeclaration.prototype.setProperty;
    return (el, prop, value, prio) => {
      for (const g of get) {
        let st;
        try { st = g.call(el); } catch (e) { continue; }
        if (st) { set.call(st, prop, value, prio); return true; }
      }
      return false;
    };
  })();
"""

# Maps families to Liberation and disables kerning and ligatures (M2 text validation).
MAP_FONTS_JS = r"""(budget_ms) => {
""" + NATIVE_STYLE_JS + r"""
  const CSS = '*, *::before, *::after { font-kerning: none !important; ' +
    'font-variant-ligatures: none !important; font-feature-settings: "kern" 0, "liga" 0 !important; }' +
    // a pseudo-element with a font of its own: an inline style cannot reach it, so the
    // element is marked and these rules map it
    ['before', 'after', 'marker'].map(p => ['Sans', 'Serif', 'Mono'].map(k =>
      `[data-sw-${p}="${k}"]::${p} { font-family: "Liberation ${k}" !important; }`).join(' ')).join(' ');
  const ICON = /icon|awesome|material|glyph|symbol|octicon|emoji|fontello|dashicons/i;
  const MONO = /mono|courier|consolas|menlo|monaco|code|lucida console|ui-monospace|sfmono/i;
  const SERIF = /^(times|georgia|garamond|palatino|cambria|charter|book antiqua|ui-serif)|serif/i;
  const counts = {sans: 0, serif: 0, mono: 0, icon: 0, shadow_roots: 0, pseudo: 0, unread: 0};
  const kind = (fam) => {
    const first = fam.split(',')[0].trim().replace(/^["']|["']$/g, '');
    if (ICON.test(first)) return null;
    if (MONO.test(first)) return 'Mono';
    if (SERIF.test(first) && !/sans/i.test(first)) return 'Serif';
    return 'Sans';
  };
  // Three passes, so that no style is read after a write (the page's styles are then
  // computed once, not once per element: on large style sheets the interleaved form took
  // over a minute, BENCHMARKS "Manual browsing triage"). 1: the document and every open
  // shadow root in it (D-098; a page's style sheets do not reach into a shadow tree, so
  // each one gets the rules too; closed roots are not reachable and stay as they are).
  // 2: every element's own font and its pseudo-elements' fonts, as the page sets them,
  // within budget_ms (elements not read keep their own fonts and are counted). 3: the
  // writes. An element whose family is inherited from a mapped ancestor gets the same
  // kind as that ancestor, as before. A pseudo-element with content is marked whenever
  // its family has a kind: where it only inherits from its element this gives the font
  // it would inherit anyway; where it declares its element's family itself it is now
  // mapped too.
  const t0 = performance.now();
  const roots = [document];
  for (let i = 0; i < roots.length; i++)
    for (const el of roots[i].querySelectorAll('*'))
      if (el.shadowRoot) { counts.shadow_roots++; roots.push(el.shadowRoot); }
  const own = [], marks = [];
  let read = 0, total = 0, stopped = false;
  for (const root of roots) {
    const els = root.querySelectorAll('*');
    total += els.length;
    if (stopped) continue;
    for (const el of els) {
      if ((read & 127) === 0 && performance.now() - t0 > budget_ms) { stopped = true; break; }
      read++;
      let k;
      try {
        k = kind(getComputedStyle(el).fontFamily);
        for (const p of ['before', 'after', 'marker']) {
          const cs = getComputedStyle(el, '::' + p);
          if (cs.content === 'none' || cs.content === 'normal') continue;
          const pk = kind(cs.fontFamily);
          if (pk) marks.push([el, p, pk]);
        }
      } catch (e) { counts.read_failed = (counts.read_failed || 0) + 1; continue; }
      if (!k) { counts.icon++; continue; }
      counts[k.toLowerCase()]++;
      own.push([el, k]);
    }
  }
  counts.unread = total - read;
  counts.read_ms = Math.round(performance.now() - t0);
  for (const root of roots) {
    const st = document.createElement('style');
    st.textContent = CSS;
    (root === document ? (document.head || document.documentElement) : root).appendChild(st);
  }
  const setAttr = Element.prototype.setAttribute;
  counts.style_failed = 0;
  for (const [el, p, k] of marks) {
    try { setAttr.call(el, 'data-sw-' + p, k); counts.pseudo++; } catch (e) { counts.style_failed++; }
  }
  for (const [el, k] of own) {
    let ok = false;
    try { ok = SW_STYLE(el, 'font-family', '"Liberation ' + k + '"', 'important'); } catch (e) { ok = false; }
    if (!ok) counts.style_failed++;
  }
  counts.ms = Math.round(performance.now() - t0);
  return counts;
}"""


# Advance and ink box of characters the Liberation faces lack, as Chromium draws them
# (its font fallback for the same font): canvas measureText (HTML Canvas 2D,
# TextMetrics). [width, left, right, ascent, descent] in px per [font, text].
MEASURE_JS = r"""(items) => {
  const c = document.createElement('canvas').getContext('2d');
  return items.map(([f, t]) => { c.font = f; const m = c.measureText(t);
    return [m.width, m.actualBoundingBoxLeft, m.actualBoundingBoxRight,
            m.actualBoundingBoxAscent, m.actualBoundingBoxDescent]; });
}"""
MEASURE_MAX = 4000              # distinct (font, cluster) pairs measured per page


@functools.lru_cache(maxsize=256)
def _utf16(text):
    """text in UTF-16 if it has characters outside the BMP, else None. Cached: a text
    node's string is sliced once per text box (Python caches a string's hash)."""
    if text.isascii() or all(ord(c) < 0x10000 for c in text):
        return None
    return text.encode("utf-16-le", "surrogatepass")


def utf16_slice(text, start, length):
    """text[start:start + length] with start and length in UTF-16 code units, as
    DOMSnapshot gives text box offsets: a character outside the BMP counts twice."""
    u = _utf16(text)
    if u is None:
        return text[start:start + length]
    return u[2 * start:2 * (start + length)].decode("utf-16-le", "replace")


def canvas_font(kind, bold, italic, size):
    return f'{"italic " if italic else ""}{700 if bold else 400} {size:g}px "Liberation {kind}"'


def px(v):
    try:
        return float(v.replace("px", ""))
    except (ValueError, AttributeError):
        return 0.0      # "normal", "auto"


def fx(v):
    return int(round(v * 64))


def parse_color(s, table=None):
    """(r, g, b, alpha) of a computed color; None for a syntax not handled. table: the
    capture's colours resolved by Chromium (capture(), "colors"), for the syntaxes read
    here only through it (oklch, oklab, lab, lch, color() spaces other than srgb)."""
    s = s.strip()
    if table and s in table:
        c = table[s]
        return tuple(c) if c else None
    try:
        if s.startswith("rgb"):
            parts = s[s.index("(") + 1:s.rindex(")")].replace("/", " ").replace(",", " ").split()
            r, g, b = (int(round(float(p))) for p in parts[:3])
            a = float(parts[3]) if len(parts) > 3 else 1.0
            return r, g, b, a
        if s.startswith("color(srgb "):
            parts = s[len("color(srgb "):s.rindex(")")].replace("/", " ").split()
            r, g, b = (int(round(float(p) * 255)) for p in parts[:3])
            a = float(parts[3]) if len(parts) > 3 else 1.0
            return r, g, b, a
    except (ValueError, IndexError):
        return None
    return None


def leading_color(s):
    """The colour at the start of a computed text-shadow (Chromium writes it first), or
    "" for none."""
    s = s.strip()
    if not s or s == "none":
        return ""
    i = s.find("(")
    if i < 0:
        return s.split()[0]
    depth = 0
    for j in range(i, len(s)):
        depth += {"(": 1, ")": -1}.get(s[j], 0)
        if depth == 0:
            return s[:j + 1]
    return s


# Chromium resolves colours it serializes in a syntax parse_color() does not read: each
# drawn on a one-pixel sRGB canvas, read back unpremultiplied (r, g, b, alpha 0..1).
# Out-of-gamut colours come back as the canvas maps them into sRGB.
RESOLVE_COLORS_JS = r"""(list) => {
  const c = document.createElement('canvas'); c.width = c.height = 1;
  const x = c.getContext('2d', {willReadFrequently: true}); const out = {};
  for (const s of list) {
    if (!CSS.supports('color', s)) { out[s] = null; continue; }
    x.clearRect(0, 0, 1, 1); x.fillStyle = s; x.fillRect(0, 0, 1, 1);
    const d = x.getImageData(0, 0, 1, 1).data;
    out[s] = [d[0], d[1], d[2], d[3] / 255];
  }
  return out; }"""

# content-visibility: auto lets Chromium skip painting content away from the viewport,
# which the capture of a whole page then lacks (blank areas, paint order 0). Such
# elements are made visible inline before the capture; content-visibility: hidden
# (content hidden on purpose, also hidden=until-found) is left alone.
REVEAL_JS = r"""() => { let n = 0;
""" + NATIVE_STYLE_JS + r"""
  const visit = root => { for (const e of root.querySelectorAll('*')) {
    try {
      if (getComputedStyle(e).contentVisibility === 'auto' && SW_STYLE(e, 'content-visibility', 'visible', 'important'))
        n++;
    } catch (err) { /* this element only (D-191, C3) */ }
    if (e.shadowRoot) visit(e.shadowRoot); } };
  visit(document); return n; }"""


# Viewport-fixed roots (fixed layers, phase 1). An element with position: fixed whose containing
# block is the viewport: no ancestor of the composed tree (through shadow hosts) has a transform,
# translate, rotate, scale, offset-path, perspective, preserve-3d, filter, backdrop-filter, layout
# or paint containment, a size container type, content-visibility other than visible, or a
# will-change naming one of these, and none is in the top layer (an open modal dialog, an open
# popover, the fullscreen element). A fixed element inside another fixed root belongs to it: one
# root per outermost element. Decided from computed styles, without scrolling. The roots are marked
# with FIXED_ATTR just before the snapshot (as UNLOADED_ATTR is) and unmarked right after it; the
# counts are for the log. Bounds: a time budget for the walk (elements not reached are not marked) and
# at most FIXED_MARKS_MAX marks (the other roots are counted as "cap"). The mark's value is a token of
# this capture: only an attribute carrying it is a mark, and an element that already has the
# attribute (the page's own) is never marked or unmarked. Ancestors that clip their fixed
# descendants (clip-path, mask, clip: rect() on a positioned box) count as containing blocks, and so
# does an inline <svg> (its foreignObject content is part of its bitmap).
FIXED_ATTR = "data-sw-fixed"
FIXED_WALK_MS = 600
LAYERS_MAX = 16                   # viewport-fixed layers per document (the rest stay in the document)
FIXED_MARKS_MAX = 4 * LAYERS_MAX
FIXED_JS = r"""(arg) => {
  const op = arg.op, token = arg.token;
  const roots = [document];
  const setAttr = Element.prototype.setAttribute, delAttr = Element.prototype.removeAttribute,
        getAttr = Element.prototype.getAttribute, hasAttr = Element.prototype.hasAttribute;
  if (op === 'unmark') {
    let n = 0;
    for (let i = 0; i < roots.length; i++)
      for (const e of roots[i].querySelectorAll('*')) {
        if (e.shadowRoot) roots.push(e.shadowRoot);
        if (getAttr.call(e, 'data-sw-fixed') === token) try { delAttr.call(e, 'data-sw-fixed'); n++; } catch (err) {}
      }
    return n;
  }
  const t0 = performance.now();
  const res = {roots: 0, ancestry: 0, topLayer: 0, cap: 0, marker: 0, stopped: false, elements: 0};
  const WILL = /(^|[\s,])(transform|translate|rotate|scale|offset-path|perspective|filter|backdrop-filter|-webkit-backdrop-filter|-webkit-filter|contain)([\s,]|$)/;
  const makesBlock = (cs) => cs.transform !== 'none' || cs.translate !== 'none' || cs.rotate !== 'none' ||
    cs.scale !== 'none' || cs.offsetPath !== 'none' || cs.perspective !== 'none' ||
    cs.transformStyle === 'preserve-3d' || cs.filter !== 'none' ||
    (cs.backdropFilter || cs.webkitBackdropFilter || 'none') !== 'none' ||
    /(^|\s)(layout|paint|strict|content)(\s|$)/.test(cs.contain || '') ||
    /size/.test(cs.containerType || '') || (cs.contentVisibility || 'visible') !== 'visible' ||
    WILL.test(cs.willChange || '') ||
    (cs.clipPath || 'none') !== 'none' || (cs.maskImage || 'none') !== 'none' ||
    (cs.webkitMaskImage || 'none') !== 'none' ||
    ((cs.position === 'absolute' || cs.position === 'fixed') && (cs.clip || 'auto') !== 'auto');
  const top = (e) => { for (const q of [':modal', ':popover-open', ':fullscreen']) {
      try { if (e.matches(q)) return true; } catch (err) {} }
    return false; };
  // [element, state]: 0 free, 1 inside a fixed root, 2 under a containing block, 3 under the top layer
  const stack = [[document.documentElement, 0]];
  while (stack.length) {
    const [el, state] = stack.pop();
    if ((res.elements & 255) === 0 && performance.now() - t0 > %BUDGET%) { res.stopped = true; break; }
    res.elements++;
    let next = state;
    try {
      if (state !== 1) {
        const cs = getComputedStyle(el);
        const fixed = cs.position === 'fixed' && el.getClientRects().length > 0;
        const tl = top(el);
        if (fixed) {
          if (state === 0 && !tl) {
            if (hasAttr.call(el, 'data-sw-fixed')) res.marker++;
            else if (res.roots >= %MARKS%) res.cap++;
            else { setAttr.call(el, 'data-sw-fixed', token); res.roots++; }
            next = 1;
          }
          else if (state === 3 || tl) res.topLayer++;
          else res.ancestry++;
        }
        if (next !== 1) {
          if (tl) next = 3;
          else if (state === 0 && (makesBlock(cs) || el.localName === 'svg')) next = 2;
        }
      }
    } catch (err) { next = state === 0 ? 2 : state; }
    const kids = [];
    if (el.shadowRoot) for (const c of el.shadowRoot.children) kids.push(c);
    for (const c of el.children) kids.push(c);
    for (let i = kids.length - 1; i >= 0; i--) stack.push([kids[i], next]);
  }
  return res;
}""".replace("%BUDGET%", str(FIXED_WALK_MS)).replace("%MARKS%", str(FIXED_MARKS_MAX))


# Lazy images (G10 A1-01 to A1-03, D-191 C1). Chromium fetches a loading="lazy" image only near
# the viewport, and many sites set an image's source from a script only when it scrolls into view;
# the capture does not scroll, so such images were cut from the page empty. Before the capture:
# lazy images are made eager and waited for; if images still look unloaded, one scroll pass in
# steps of the viewport's height goes down to the page height measured before it (a feed that
# grows as it is scrolled is not followed) and back to where the page was; then a last wait.
# Every step is bounded, and the whole within the time the request has left. An image still
# loading, or without any source, at the capture is marked and sent as an UNAVAILABLE placeholder
# instead of a crop of whatever is behind it.
ACQUIRE_MAX_S = 9.0          # at most, in all
LAZY_WAIT_MS = 3000          # waiting for the images made eager, at most
SCROLL_PASS_MS = 3000        # the scroll pass, at most
SCROLL_STEPS_MAX = 60        # viewport heights, at most
SCROLL_STEP_MS = 60          # after each step (two animation frames first)
FINAL_WAIT_MS = 3000         # after the pass, at most
CAPTURE_RESERVE_S = 20.0     # of the request's deadline, left for capture and conversion
UNLOADED_ATTR = "data-sw-unloaded"

LAZY_JS = r"""(arg) => {
  const op = typeof arg === 'string' ? arg : arg[0], below = typeof arg === 'string' ? null : arg[1];
  const roots = [document];
  for (let i = 0; i < roots.length; i++)
    for (const el of roots[i].querySelectorAll('*'))
      if (el.shadowRoot) roots.push(el.shadowRoot);
  const imgs = [];
  for (const r of roots) for (const e of r.querySelectorAll('img')) imgs.push(e);
  const setAttr = Element.prototype.setAttribute, getAttr = Element.prototype.getAttribute,
        delAttr = Element.prototype.removeAttribute, rect = Element.prototype.getBoundingClientRect;
  const d = (C, k) => Object.getOwnPropertyDescriptor(C.prototype, k).get;
  const complete = d(HTMLImageElement, 'complete'), nw = d(HTMLImageElement, 'naturalWidth'),
        nh = d(HTMLImageElement, 'naturalHeight'), cur = d(HTMLImageElement, 'currentSrc');
  const state = (e) => { try {
      const b = rect.call(e);
      if (!(b.width >= 1 && b.height >= 1)) return null;
      const c = complete.call(e), w = nw.call(e), src = cur.call(e) || '';
      return {loading: !c, strict: !c || (w === 0 && !src),
              suspect: b.width >= 32 && b.height >= 32 && (!c || w <= 2 || nh.call(e) <= 2 || src.startsWith('data:'))};
    } catch (err) { return null; } };
  if (op === 'eager') {
    let n = 0;
    for (const e of imgs) try { if (getAttr.call(e, 'loading') === 'lazy') { setAttr.call(e, 'loading', 'eager'); n++; } } catch (err) {}
    return n;
  }
  if (op === 'count') {
    let strict = 0, suspect = 0, loading = 0;
    for (const e of imgs) { const s = state(e); if (s) { strict += s.strict; suspect += s.suspect; loading += s.loading; } }
    return {imgs: imgs.length, strict, suspect, loading};
  }
  if (op === 'unmark') {
    let n = 0;
    for (const r of roots) for (const e of r.querySelectorAll('[data-sw-unloaded]')) try { delAttr.call(e, 'data-sw-unloaded'); n++; } catch (err) {}
    return n;
  }
  if (op === 'mark') {
    // the split is for the log (F2 a): still loading, or complete without any source; of
    // these, how many lie below the scroll pass's height `below` (never reached by it)
    let n = 0, loading = 0, nosrc = 0, deep = 0;
    for (const e of imgs) try {
      delAttr.call(e, 'data-sw-unloaded');
      const s = state(e);
      if (s && s.strict) {
        setAttr.call(e, 'data-sw-unloaded', '1'); n++;
        if (s.loading) loading++; else nosrc++;
        if (below !== null && rect.call(e).top + scrollY >= below) deep++;
      }
    } catch (err) {}
    return {n, loading, nosrc, below: below === null ? null : deep,
            height: Math.round(document.documentElement.scrollHeight)};
  }
  return null;
}"""
# waits for the images with a box that are still loading, at most ms
LAZY_WAIT_JS = r"""(ms) => new Promise(done => {
  const t0 = performance.now();
  const imgs = [...document.images].filter(e => { try {
    const b = e.getBoundingClientRect(); return !e.complete && b.width >= 1 && b.height >= 1; } catch (err) { return false; } });
  if (!imgs.length) return done(0);
  let left = imgs.length;
  const one = () => { if (--left <= 0) done(Math.round(performance.now() - t0)); };
  for (const e of imgs) { e.addEventListener('load', one, {once: true}); e.addEventListener('error', one, {once: true}); }
  setTimeout(() => done(-1), ms);
})"""
SCROLL_PASS_JS = r"""async ({max_steps, max_ms, step_ms}) => {
  const t0 = performance.now(), d = document.documentElement;
  const sx = scrollX, sy = scrollY, h0 = d.scrollHeight, vh = Math.max(1, innerHeight);
  const frame = () => new Promise(r => { let done = false; const f = () => { if (!done) { done = true; r(); } };
    requestAnimationFrame(() => requestAnimationFrame(f)); setTimeout(f, 100); });
  let steps = 0;
  for (let y = 0; y < h0 && steps < max_steps && performance.now() - t0 < max_ms; y += vh) {
    window.scrollTo({left: sx, top: y, behavior: 'instant'}); steps++;
    await frame();
    await new Promise(r => setTimeout(r, step_ms));
  }
  window.scrollTo({left: sx, top: sy, behavior: 'instant'});
  await frame();
  return {steps, h0, h1: d.scrollHeight, ms: Math.round(performance.now() - t0)};
}"""


SCROLL_AT_JS = "() => [scrollX, scrollY]"
# every scroll the capture makes is instantaneous, whatever scroll-behavior the page sets (CSSOM View ScrollToOptions)
SCROLL_TO_JS = "([x, y]) => { scrollTo({left: x, top: y, behavior: 'instant'}); return [scrollX, scrollY]; }"


def acquire_images(world, budget_s=ACQUIRE_MAX_S, scroll=True):
    """C1, the acquisition phase (separate from the consistent capture, D-191 R1): makes
    lazy images load, within budget_s seconds, in the capture's world (world.World); returns
    what was done (for the log). The page's own scripts run meanwhile and may react to the
    scroll pass: the capture that follows starts from the state this leaves. Never fails the
    capture; the scroll position is restored on every exit.
    scroll False (D-200 item 5, a refresh or late recapture): the light acquisition, without
    the scroll pass (a growing feed is not extended): lazy images are made eager and the
    images that have a box and are still loading are waited for, once, within the budget;
    "waited" is how many were loading at the start of the wait."""
    t0 = time.monotonic()
    res = {"eager": 0, "pass": None, "wait_ms": [], "light": not scroll}
    left = lambda: budget_s - (time.monotonic() - t0)

    def ms(cap):
        return int(max(0.0, min(cap / 1000.0, left())) * 1000)

    at = None
    try:
        res["eager"] = world.run(LAZY_JS, "eager")
        if not scroll:
            res["waited"] = (world.run(LAZY_JS, "count") or {}).get("loading", 0)
            if res["waited"] and ms(LAZY_WAIT_MS) > 0:
                res["wait_ms"].append(world.run(LAZY_WAIT_JS, ms(LAZY_WAIT_MS)))
            res["ms"] = int((time.monotonic() - t0) * 1000)
            return res
        if res["eager"] and ms(LAZY_WAIT_MS) > 0:
            res["wait_ms"].append(world.run(LAZY_WAIT_JS, ms(LAZY_WAIT_MS)))
        before = world.run(LAZY_JS, "count")
        res["before"] = before
        if before and before.get("suspect") and ms(SCROLL_PASS_MS) > 0:
            at = world.run(SCROLL_AT_JS)
            res["pass"] = world.run(SCROLL_PASS_JS, {"max_steps": SCROLL_STEPS_MAX,
                                                     "max_ms": ms(SCROLL_PASS_MS), "step_ms": SCROLL_STEP_MS})
            res["eager"] += world.run(LAZY_JS, "eager") or 0
            if ms(FINAL_WAIT_MS) > 0:
                res["wait_ms"].append(world.run(LAZY_WAIT_JS, ms(FINAL_WAIT_MS)))
    except Exception as e:                  # the page's own state: logged, never fatal
        res["error"] = str(e).splitlines()[0][:120]
    finally:
        if at is not None:                  # the pass restores it itself; this covers its failure
            try:
                world.run(SCROLL_TO_JS, at)
            except Exception:
                pass
    res["ms"] = int((time.monotonic() - t0) * 1000)
    return res


def mark_unloaded(world, op="mark", below=None):
    """Marks every image still loading or without a source (UNLOADED_ATTR), just before the
    snapshot reads the attributes; returns {"n", "loading", "nosrc", "below", "height"}: how
    many, split into still loading and complete without a source, how many of them lie below
    `below` (the height the scroll pass reached; None without a pass) and the page's height
    at marking (log only). op "unmark" removes the marks again, right after the snapshot (the
    page is left as it was), and returns how many."""
    try:
        r = world.run(LAZY_JS, [op, below])
    except Exception:
        r = None
    if op != "mark":
        return r or 0
    return r if isinstance(r, dict) else {"n": 0, "error": "mark failed"}


def mark_fixed(world, op="mark", token=""):
    """Marks the viewport-fixed roots (FIXED_JS) just before the snapshot reads the attributes, with
    the value `token`; returns {"roots", "ancestry", "topLayer", "cap", "marker", "stopped", "elements",
    "ms", "token"} (the log, the counters and the check of the marks), {"roots": 0, "error": ...} if
    the script failed (an attempt may have left marks: the caller unmarks). op "unmark" removes the
    marks that carry the token, right after the snapshot (the page is left as it was), and returns
    how many."""
    t0 = time.monotonic()
    err = "no result"
    r = None
    try:
        r = world.run(FIXED_JS, {"op": op, "token": token})
    except Exception as e:
        err = str(e).splitlines()[0][:120] if str(e) else "error"
    if op != "mark":
        return r or 0
    if not isinstance(r, dict):
        return {"roots": 0, "error": err, "ancestry": 0, "topLayer": 0, "token": token}
    r["ms"], r["token"] = int((time.monotonic() - t0) * 1000), token
    return r


def over_white(c):
    r, g, b, a = c
    a = min(max(a, 0.0), 1.0)
    return tuple(int(round(v * a + 255 * (1 - a))) for v in (r, g, b))


SETTLE_MS = 1000         # after acquisition: at most this long until the layout stops changing
SETTLE_POLL_MS = 100


def settle_layout(world, max_ms=SETTLE_MS):
    """After the acquisition: waits until two readings of LAYOUT_JS SETTLE_POLL_MS apart agree,
    at most max_ms; returns the time taken. Pages that keep changing are captured anyway:
    the bitmaps are verified one by one (bitmaps.BandSource)."""
    t0 = time.monotonic()
    try:
        was = world.run(LAYOUT_JS)
        while (time.monotonic() - t0) * 1000 + SETTLE_POLL_MS <= max_ms:
            time.sleep(SETTLE_POLL_MS / 1000)
            now = world.run(LAYOUT_JS)
            if now == was:
                break
            was = now
    except Exception:
        pass
    return int((time.monotonic() - t0) * 1000)


def capture(page, cdp, full_shot=False, natural=False, acquire_s=ACQUIRE_MAX_S, scroll=True):
    """Snapshot of the loaded page: dict for to_page(), plus timings in ms. With
    full_shot, also a screenshot of the whole page (up to SCREENSHOT_MAX_HEIGHT) when it
    has content for bitmaps, for converting the capture later without the page;
    otherwise the converter takes the pixels it needs from the live page (prepare()). With
    `natural`, the intrinsic sizes of the images are read too (log only, D6 P0).

    Two phases (D-191 R1): acquisition (acquire_images, skipped with acquire_s None, as for a
    second capture of the same load; without its scroll pass with scroll False, D-200),
    during which the page may react freely, then a settle and the consistent capture, whose
    bitmaps the converter verifies against this snapshot (bitmaps.BandSource). Every script runs in the capture's isolated world (world.World)."""
    from .worker import settle
    from .world import World
    world = World.of(cdp)
    world.fresh()                   # this document's world (the page may have navigated)
    t = {}
    lazy = acquire_images(world, max(0.0, min(ACQUIRE_MAX_S, acquire_s)), scroll) if acquire_s is not None else None
    if lazy and (lazy.get("pass") or lazy.get("eager") or any(m != 0 for m in lazy.get("wait_ms", ()))):
        t["settle_ms"] = settle_layout(world)
    t0 = time.monotonic()
    revealed = world.run(REVEAL_JS)
    if revealed:
        settle(page, world=world)   # the revealed content's own layout replaces its placeholder size
    t["reveal_ms"] = int((time.monotonic() - t0) * 1000)
    t0 = time.monotonic()
    mapped = world.run(MAP_FONTS_JS, MAP_FONTS_BUDGET_MS)
    # web fonts still loading: waited for, within FONTS_READY_MS (the mapped faces are
    # local; this matters for icon fonts and for the pixels of glyph bitmaps)
    t["fonts_ready"] = world.run(FONTS_READY_JS, FONTS_READY_MS)
    t["fonts_ms"] = int((time.monotonic() - t0) * 1000)
    layout = world.run(LAYOUT_JS)
    nat = []
    if natural:
        try:
            nat = world.run(NATURAL_JS)
        except Exception:               # log only: never fail a capture for it
            nat = []
    # every mark made before the snapshot is removed right after it, on every path: an attempt that
    # failed or was interrupted counts as having marked
    token = secrets.token_hex(8)
    split = {"n": 0, "error": "interrupted"}
    fixed = {"roots": 0, "error": "interrupted", "token": token}
    t0 = time.monotonic()
    try:
        split = mark_unloaded(world, below=((lazy or {}).get("pass") or {}).get("h0"))
        fixed = mark_fixed(world, "mark", token)
        t0 = time.monotonic()
        snap = cdp.send("DOMSnapshot.captureSnapshot", {"computedStyles": STYLE_PROPS,
                                                        "includePaintOrder": True})
    finally:
        if split.get("n") or split.get("error"):
            mark_unloaded(world, "unmark")
        if fixed.get("roots") or fixed.get("error"):
            mark_fixed(world, "unmark", token)
    unloaded = split.get("n", 0)
    t["snapshot_ms"] = int((time.monotonic() - t0) * 1000)
    shot = None
    strings, doc = snap["strings"], snap["documents"][0]
    t0 = time.monotonic()
    ck = [S[p] for p in COLOR_PROPS]
    vals = set()
    for d in snap["documents"]:
        for st_ in d["layout"]["styles"]:
            for k in ck:
                if k < len(st_) and st_[k] >= 0:
                    vals.add(strings[st_[k]])
            k = S["text-shadow"]
            if k < len(st_) and st_[k] >= 0:
                vals.add(leading_color(strings[st_[k]]))
    unread = sorted(v for v in vals if v and parse_color(v) is None)
    colors = world.run(RESOLVE_COLORS_JS, unread) if unread else {}
    t["colors_ms"] = int((time.monotonic() - t0) * 1000)
    names = doc["nodes"].get("nodeName", [])
    lay = doc["layout"]
    masks = [S["mask-image"], S["-webkit-mask-image"]]
    if full_shot and (any(is_replaced(strings[names[n]]) for n in lay["nodeIndex"] if n < len(names)) \
            or (mapped or {}).get("icon") \
            or any(not t.isascii() and t.encode("cp1252", "replace").count(b"?") > t.count("?")
                   for t in strings) \
            or any(len(st_) > k and st_[k] >= 0 and strings[st_[k]] not in ("none", "") for st_ in lay["styles"] for k in masks)):
        t0 = time.monotonic()
        h = min(int(math.ceil(doc.get("contentHeight", 0))), SCREENSHOT_MAX_HEIGHT)
        w = int(math.ceil(doc.get("contentWidth", 0)))
        if w > 0 and h > 0:
            shot = page.screenshot(full_page=True, clip={"x": 0, "y": 0, "width": w, "height": h},
                                   type="png", animations="disabled", caret="hide")
        t["screenshot_ms"] = int((time.monotonic() - t0) * 1000)
    return {"snapshot": snap, "screenshot": shot, "mapped": mapped, "colors": colors,
            "revealed": revealed, "title": page.title(), "url": page.url, "layout": layout,
            "viewport": page.viewport_size, "natural": nat, "lazy": lazy, "unloaded": unloaded,
            "unloaded_split": split, "fixed": fixed}, t


ANCHOR_SCAN = 64     # nodes after a target without a box searched for one


def fragment_targets(names, attrs, strings, layout_of, bounds):
    """{fragment name: (x, y) fx} for the elements a URL fragment can name (D-115): the
    first element with an id, else the first <a> with a name, in document order. The
    position is the top of the element's first layout box (an element without one, such
    as an empty inline element, takes the next box in document order). The horizontal
    position is 0: a document is never wider than the client's viewport."""
    ids, named = {}, {}
    for n, a in enumerate(attrs):
        for i in range(0, len(a) - 1, 2):
            k = strings[a[i]].lower()
            if k == "id" or (k == "name" and n < len(names) and names[n] == "A"):
                v = strings[a[i + 1]]
                d = ids if k == "id" else named
                if v and v not in d:
                    d[v] = n
    out = {}
    for d in (named, ids):          # ids take precedence
        for v, n in d.items():
            m = next((m for m in range(n, min(n + ANCHOR_SCAN, len(names))) if m in layout_of), None)
            if m is not None:
                out[v] = (0, fx(max(0.0, bounds[layout_of[m]][1])))
    return out


class Targets:
    """The target_node values of one session (PROTOCOL.md 9.5): one per element of a page
    load, the same in every document of that load, never reused for another element within
    the session (the count goes on across loads). Elements are named by their
    backendNodeId, which is stable while the document lives."""
    def __init__(self):
        self.next, self.map, self.load = 1, {}, None

    def page_load(self, key):
        """Starts naming the elements of the page load key, unless it is the current one."""
        if key != self.load:
            self.load, self.map = key, {}

    def of(self, bid):
        tn = self.map.get(bid)
        if tn is None:
            tn = self.map[bid] = self.next
            self.next = min(self.next + 1, 0xFFFFFFFF)
        return tn


class Converter:
    def __init__(self, fonts, face_info, policy, limits=None, store=None, strategy=None,
                 interaction=False, targets=None, frames="off"):
        """policy: the session's imgenc.Policy (format, palette, enabled codecs); limits: its
        imgplan.Limits, which decide the capture limits (D-137 U6), None for none (tools);
        store: the session's imgsrc.CandidateStore (D-137 U7), a private one when None.
        interaction: the session enabled INTERACTION (regions for controls, control bitmaps).
        targets: backendNodeId -> target_node, kept by the caller for one page load
        (Targets); a private one when None. frames: "off" (frame content is not shown) or
        "show" (frame boxes become bitmaps, D-212)."""
        from swcore.imgsrc import CandidateStore
        if frames not in FRAMES_MODES:
            raise ValueError(f"frames: {frames!r}")
        self.frames = frames
        self.interaction, self.targets = interaction, targets if targets is not None else Targets()
        self.fonts, self.face_info, self.policy, self.limits = fonts, face_info, policy, limits
        self.fmt, self.palette = policy.fmt, policy.palette
        self.store = store if store is not None else CandidateStore(policy, limits)
        self.strategy = strategy    # imgresize.Strategy of the session, or None (D6.2)

    def frame_decision(self, info):
        """What becomes of one visible frame box (D-212): "show" (a bitmap of Chromium's pixels),
        "placeholder" (an UNAVAILABLE placeholder) or "omit" (nothing, as before D-212). info:
        {"tag", "host", "box" (x, y, w, h) px, "in_snapshot", "in_view", "lazy"}. The single
        point where a later content filter (ROADMAP section I) decides per frame; it never
        overrides the network guard, which acts on requests."""
        return "show" if self.frames == "show" else "omit"

    def readability_fill(self, why, cand, names, parent, style_of, lay, paint, rect_of, content_state,
                         rootof, add, rgba, page_bg, st):
        """D-224: a box whose background image is a single gradient, left out of the background
        bitmaps because of its own content over it, is filled with the mean of the gradient's
        stops (each over the colour the client shows behind it) when the text standing directly on
        it would be more legible: the worst contrast ratio of that text against what the client
        shows now is below BG_FILL_ADEQUATE, and the fill raises it by BG_FILL_GAIN at least.
        No pixels, no capture; text on a box of its own inside it is not counted. Counts only."""
        out = {"considered": 0, "filled": 0}
        qs = [q for q, w in why.items() if w == "content over it"]
        if not qs or not BG_FILL:
            return out
        t0 = time.perf_counter()

        def note(k):
            out[k] = out.get(k, 0) + 1

        def fill_of(n):
            s_ = style_of.get(n)
            c = rgba(s_[S["background-color"]]) if s_ is not None else None
            return c if c is not None and c[3] > 0 else None

        def shown_behind(q):
            """What the client shows under box q's content today: the nearest filled box (blended
            over white, as the RECTs are), else the document's background."""
            n = q
            while 0 <= n < len(names):
                c = fill_of(n)
                if c is not None:
                    return over_white(c)
                n = parent[n] if n < len(parent) else -1
            return page_bg

        plan = {}
        for q in qs:
            out["considered"] += 1
            s_ = style_of[q]
            v = s_[S["background-image"]]
            kinds = bg_layers(v)
            if kinds != ("gradient",):
                note("not one gradient")
                continue
            stops = gradient_stops(v)
            if not stops:
                note("unparsed")
                continue
            behind = shown_behind(q)
            mix = [tuple(a * c + (1 - a) * b for c, b in zip((r, g, bl), behind)) for r, g, bl, a in stops]
            rep_ = tuple(int(round(sum(m[i] for m in mix) / len(mix))) for i in range(3))
            plan[q] = (behind, rep_, [])
        if plan:
            # the text standing directly on each planned box: its nearest box with a fill or a
            # background image is the planned box itself
            memo = {}

            def surface(n):
                path, res = [], -1
                while 0 <= n < len(names):
                    if n in memo:
                        res = memo[n]
                        break
                    path.append(n)
                    s_ = style_of.get(n)
                    if n in plan or fill_of(n) is not None or (s_ is not None and s_[S["background-image"]] not in ("none", "")):
                        res = n
                        break
                    n = parent[n] if n < len(parent) else -1
                for p_ in path:
                    memo[p_] = res
                return res

            for li, n in enumerate(lay["nodeIndex"]):
                if lay["text"][li] < 0 or not (0 <= n < len(parent)):
                    continue
                q = surface(parent[n])
                if q not in plan:
                    continue
                s_ = style_of.get(n)
                if s_ is None or s_[S["visibility"]] != "visible":
                    continue
                _, inv = content_state(parent[n])
                if inv:
                    continue
                c = rgba(s_[S["-webkit-text-fill-color"]]) or rgba(s_[S["color"]])
                if c is None or c[3] <= 0:
                    continue
                plan[q][2].append(over_white(c))
        for q, (behind, rep_, texts) in plan.items():
            if not texts:
                note("no text on it")
                continue
            now = min(contrast(t, behind) for t in texts)
            new = min(contrast(t, rep_) for t in texts)
            if now >= BG_FILL_ADEQUATE:
                note("adequate")
                continue
            if new < now + BG_FILL_GAIN:
                note("no gain")
                continue
            o = rect_of.get(q)
            if o is not None:
                o["fill"], o["flags"] = rep_, o["flags"] | 1
            else:
                li_q, o_q, clip_q, _ = cand[q]
                x, y, w, h = lay["bounds"][li_q]
                add(o_q, 0, {"op": P().RECT, "bounds": (fx(x), fx(y), fx(w), fx(h)), "flags": 1, "fill": rep_,
                             "borders": [(0, 0, (0, 0, 0))] * 4}, clip_q, rootof(q))
                st["rects"] += 1
            out["filled"] += 1
        out["ms"] = round((time.perf_counter() - t0) * 1000, 2)
        return out

    def frame_regions(self, fscan, frame_at, frame_seen, bids, regions, rinfo, targets, target_dom, links,
                      n_controls, st):
        """Regions inside the frames shown (D-214, PROTOCOL.md 9.5.1), after their pixels were taken:
        LINK, BUTTON and CHECKBOX elements of each frame document read by frames.scan, at the paint
        order of the main document's frame element (what the document paints above the frame covers
        them, as it covers the image), clipped to every frame's content box and the element's clip.
        None for a frame whose image was not drawn, in a viewport-fixed layer, altered (9.5.1), moved
        since the snapshot, scaled (its content box differs from its viewport), too large to read
        whole, or whose visible state changed while its pixels were taken."""
        from .frames import DEPTH_MAX, FRAME_REGIONS_MAX
        fs, fl = {}, {}
        # D-228: the frames left without regions because they changed while their pixels were
        # taken ({frame id: it would have regions}), and the frames read as unchanged (for the
        # worker's bounded recovery; never logged)
        st["frames_changed"], st["frames_stable"] = {}, set()

        def count(why):
            fs[why] = fs.get(why, 0) + 1
        by_bid = {}
        for n_, b_ in enumerate(bids):
            by_bid.setdefault(b_, n_)
        changed = fscan.redigest() if any(by_bid.get(o.bid) in frame_seen and o.doc is not None
                                          for o in fscan.owners) else set()

        def emit(own, n, order, origin, clipr, chain, img, depth):
            fd = own.doc
            if fd is None:
                count(own.why or "not read")
                return
            if fd.frame_id in changed:
                count("changed while its pixels were taken")
                st["frames_changed"][fd.frame_id] = bool(fd.items or fd.owners)
                return
            st["frames_stable"].add(fd.frame_id)
            if fd.over:
                count("too large to read whole")
                return
            if abs(own.box[2] - fd.size[0]) > 1 or abs(own.box[3] - fd.size[1]) > 1:
                count("scaled")
                return
            chain = chain + [{"owner": own.bid, "frame": fd.frame_id, "loader": fd.loader, "box": own.box,
                              "digest": fd.digest, "size": fd.size, "scroll": fd.scroll}]
            k = 0
            for key, v in fd.labels.items():       # D-225 counters, log only
                if isinstance(v, dict):
                    for x, c in v.items():
                        fl.setdefault(key, {})[x] = fl.get(key, {}).get(x, 0) + c
                else:
                    fl[key] = fl.get(key, 0) + v
            for kind, flags, href, rects, bid, ctl in fd.items:
                if k >= FRAME_REGIONS_MAX:
                    count("over the regions of a frame")
                    break
                tn = self.targets.of(("frame", fd.frame_id, fd.loader, bid))
                if tn not in rinfo:
                    if n_controls[0] >= MAX_CONTROL_REGIONS:
                        st["regions_dropped"] = st.get("regions_dropped", 0) + 1
                        break
                    n_controls[0] += 1
                    rinfo[tn] = (kind, flags, display_url(href) if kind == LINK else b"")
                    targets[tn] = (bid, kind, {"chain": chain, "image": img}) if ctl is None else \
                        (bid, kind, {"chain": chain, "image": img}, {"control": ctl})
                    target_dom[tn] = n
                    if kind == LINK:
                        links[tn] = href
                k += 1
                for r in rects:
                    rect = intersect(clipr, (origin[0] + r[0], origin[1] + r[1], r[2], r[3]))
                    if rect[2] > 0 and rect[3] > 0:
                        regions.append((order, len(regions), tn, rect, -1))
            fs["regions"] = fs.get("regions", 0) + k
            fs["documents"] = fs.get("documents", 0) + 1
            for ch in fd.owners:
                if depth >= DEPTH_MAX:
                    count("deeper than the frame depth")
                    continue
                if ch.eff:
                    count(ch.eff)
                    continue
                cb = (origin[0] + ch.box[0], origin[1] + ch.box[1], ch.box[2], ch.box[3])
                emit(ch, n, order, cb[:2], intersect(clipr, cb), chain, img, depth + 1)

        for own in fscan.owners:
            n = by_bid.get(own.bid)
            im = self.images.get(frame_seen[n]["image_id"]) if n in frame_seen else None
            if n is None or n not in frame_at or im is None or im.candidate is None:
                count("image not drawn")
                continue
            order, clip, lr, sbox = frame_at[n]
            if lr >= 0:
                count("in a fixed layer")
                continue
            if own.eff:
                count(own.eff)
                continue
            if any(abs(own.border[i] - sbox[i]) > 1 for i in range(4)):
                count("moved since the snapshot")
                continue
            clipr = intersect(clip, own.box) if clip is not None else own.box
            emit(own, n, order, own.box[:2], clipr, [], frame_seen[n]["image_id"], 1)
        fs.update({f"scan: {k}": v for k, v in fscan.stats.items()})
        st["frame_regions"] = fs
        st["frame_labels"] = fl

    def to_page(self, cap, announced):
        """(Page, statistics) for a capture."""
        from swcore.session import Page
        snap = cap["snapshot"]
        strings = snap["strings"]
        doc = snap["documents"][0]
        nodes, lay, tb = doc["nodes"], doc["layout"], doc["textBoxes"]
        st = {"rects": 0, "texts": 0, "images": 0, "replaced_chars": 0, "icon_runs": 0,
              "no_face_runs": 0, "unknown_colors": 0, "clipped_out": 0, "fallback_glyphs": 0, "masked": 0,
              "dropped_chars": 0, "compat_chars": 0, "math_letters": 0, "glyph_chars": 0,
              "frame_documents": len(snap["documents"]) - 1, "chars": 0}
        frame_state = {}        # node -> what became of a frame element (log only, D-212)
        frame_at = {}           # node -> (paint order, clip, layer, box) of a frame shown (D-214)
        frame_seen = {}         # node -> the DRAW_IMAGE object of a frame whose image was drawn
        self.strings = strings
        names = [strings[i] if i >= 0 else "" for i in nodes.get("nodeName", [])]
        parent = nodes.get("parentIndex", [])
        attrs = nodes.get("attributes", [])
        base = strings[doc["baseURL"]] if doc.get("baseURL", -1) >= 0 else cap.get("url", "")
        links, link_url, link_memo, regions, blockers = {}, {}, {}, [], []
        target_dom = {}         # target_node -> node index of its element (a link's <a>)
        rinfo = {}              # target_node -> (kind, flags, text) of the regions
        st["links"] = st["links_other_scheme"] = st["regions_covered"] = 0
        st["transparent_text"] = st["effect_text"] = st["stroke_text"] = 0
        table = cap.get("colors") or {}

        def rgba(v):
            return parse_color(v, table)

        def link_of(n):
            """The node of the nearest <a href> containing node n (-1: none, or a
            destination other than http and https; its URL is link_url[node])."""
            path, res = [], -1
            while 0 <= n < len(names):
                if n in link_memo:
                    res = link_memo[n]
                    break
                path.append(n)
                if names[n] == "A" and n < len(attrs):
                    a = attrs[n]
                    href = next((strings[a[i + 1]] for i in range(0, len(a) - 1, 2)
                                 if strings[a[i]].lower() == "href"), None)
                    if href is not None:
                        url = urljoin(base, href.strip())
                        if urlsplit(url).scheme in ("http", "https"):
                            link_url[n] = url
                            res = n
                        else:
                            st["links_other_scheme"] += 1
                        break
                n = parent[n] if n < len(parent) else -1
            for q in path:
                link_memo[q] = res
            return res

        bids = nodes.get("backendNodeId", [])

        def region(order, n, rect, clip, style):
            # the browser's hit test passes through a box with pointer-events: none (D-200)
            if style[S["pointer-events"]] == "none":
                return
            a = link_of(n)
            if a < 0 or not (0 <= a < len(bids)):
                return
            tn = self.targets.of(bids[a])
            if tn not in rinfo:
                links[tn] = link_url[a]
                rinfo[tn] = (LINK, 0, display_url(link_url[a]))
                targets[tn] = (bids[a], LINK)
                target_dom[tn] = a
            if clip is not None:
                rect = intersect(clip, rect)
            if rect[2] > 0 and rect[3] > 0:
                regions.append((order, len(regions), tn, rect, rootof(n)))

        # form controls and other clickable elements (INTERACTION, 9.5)
        def rare(key):
            d = nodes.get(key) or {}
            return d.get("index", []), d.get("value", [])

        vi, vv = rare("inputValue")
        values = {i: strings[v] for i, v in zip(vi, vv) if v >= 0}
        ti, tv = rare("textValue")
        values.update({i: strings[v] for i, v in zip(ti, tv) if v >= 0})
        checked = set(rare("inputChecked")[0])
        fields = {}             # target_node -> (flags, value_key) of the TEXT_INPUT regions
        targets = {}            # target_node -> (backendNodeId, kind) of every region
        room = [REGION_VALUES_MAX]
        n_controls = [0]

        def attr(n, name):
            a = attrs[n] if n < len(attrs) else ()
            return next((strings[a[i + 1]] for i in range(0, len(a) - 1, 2) if strings[a[i]].lower() == name),
                        None)

        def ancestors(n):
            n = parent[n] if 0 <= n < len(parent) else -1
            while 0 <= n < len(names):
                yield n
                n = parent[n] if n < len(parent) else -1

        # D-225: a <label> whose control (HTML label.control, predicted here from the snapshot:
        # for= in the label's own tree, else its first labelable descendant) is a checkbox, a radio
        # button or a button has the control's kind and flags, and a region over the label's own
        # boxes; the live page's label.control is checked again before the click (interact.py).
        lab = {"labels": 0, "with_regions": 0, "kinds": {}, "excluded": {}, "invisible_controls": {},
               "invisible_labelled": {}}
        label_ctl = {}          # label node -> its control's node, for the labels with a region
        label_memo = {}
        scope_memo, ids = {}, [None]
        neutral = [""] * len(STYLE_PROPS)

        def lab_count(d, k):
            d[k] = d.get(k, 0) + 1

        shadow = set(rare("shadowRootType")[0])     # the snapshot marks every node of a shadow tree

        def scope_of(k):
            """k's tree: -1 for the document, else the host of its shadow tree (nested shadow trees
            are not told apart here: the live label.control decides before the click)."""
            path = []
            while k not in scope_memo:
                path.append(k)
                if k not in shadow:
                    scope_memo[k] = -1
                    break
                p = parent[k] if 0 <= k < len(parent) else -1
                if p < 0 or p not in shadow:
                    scope_memo[k] = p
                    break
                k = p
            r = scope_memo[k]
            for q in path:
                scope_memo[q] = r
            return r

        def by_id(n, ident):
            if ids[0] is None:
                ids[0] = {}
                for k in range(min(len(names), len(parent))):
                    v = attr(k, "id")
                    if v is not None:
                        ids[0].setdefault((scope_of(k), v), k)
            return ids[0].get((scope_of(n), ident))

        def click_control(k):
            """A checkbox, radio button or button element (log only)."""
            return names[k] == "BUTTON" or (names[k] == "INPUT" and (
                input_type(attr(k, "type")) in ("checkbox", "radio") or input_type(attr(k, "type")) in BUTTON_TYPES))

        def labelable(k):
            return names[k] in LABELABLE and not (names[k] == "INPUT" and input_type(attr(k, "type")) == "hidden")

        def first_labelable(n):
            """(node, None) of the first labelable descendant of n in tree order, or (None, why):
            the snapshot lists a subtree right after its root; the nodes of another tree (a shadow
            tree inside the label) are not its descendants."""
            inside_ = {n}
            end = min(len(names), len(parent))
            for k in range(n + 1, min(end, n + 1 + LABEL_SCAN_MAX)):
                p = parent[k]
                if p not in inside_:
                    return None, "no control"
                inside_.add(k)
                if (k in shadow) != (n in shadow) or scope_of(k) != scope_of(n):
                    continue
                if labelable(k):
                    return k, None
            return None, "no control" if n + 1 + LABEL_SCAN_MAX >= end else "subtree over the cap"

        def invisible_why(k):
            """Why control k cannot be seen (log only), or None."""
            li_ = layout_of.get(k)
            if li_ is None:
                return "no box"
            def sv(q, prop):
                v = style_of.get(q)
                return v[S[prop]] if v is not None and len(v) == len(STYLE_PROPS) else ""
            if sv(k, "visibility") not in ("visible", ""):
                return "hidden"
            if sv(k, "opacity") == "0" or any(sv(a, "opacity") == "0" for a in ancestors(k)):
                return "opacity 0"
            b = lay["bounds"][li_]
            if b[2] * b[3] <= TINY_CONTROL_PX:
                return "tiny"
            return None

        def label_kind(n):
            """((kind, flags) or None, why not) of label n from its control (memoised per label);
            a label without one keeps the other rules (a role, cursor: pointer)."""
            if n in label_memo:
                return label_memo[n]
            lab["labels"] += 1
            f = attr(n, "for")
            if f is not None:
                c = by_id(n, f)
                why = None if c is not None and labelable(c) else "no control"
            else:
                c, why = first_labelable(n)
            res = None
            if why is None:
                t = input_type(attr(c, "type")) if names[c] == "INPUT" else None
                if not (names[c] == "BUTTON" or t in ("checkbox", "radio") or t in BUTTON_TYPES):
                    why = "other control"
            if why is None:
                res = interactive_kind(c, neutral)
                if res is None or res[0] not in (CHECKBOX, BUTTON):
                    disabled = attr(c, "disabled") is not None or any(
                        names[a] == "FIELDSET" and attr(a, "disabled") is not None for a in ancestors(c))
                    why, res = ("disabled control" if disabled else "control not eligible"), None
            if res is None:
                lab_count(lab["excluded"], why)
            else:
                label_ctl[n] = c
                iw = invisible_why(c)
                if iw:
                    lab_count(lab["invisible_labelled"], iw)
            label_memo[n] = (res, why)
            return label_memo[n]

        def interactive_kind(n, s):
            """(kind, flags) of an element the user can act on, or None (D9-INTERACTION 3.2):
            disabled, read-only, inert and pointer-events: none elements have none, and
            nothing inside a control (its own shadow content) or a link has one."""
            name = names[n]
            if name in FRAME_HOSTS:     # never a region: clicks would act inside the frame (D-212)
                return None
            if s[S["pointer-events"]] == "none" or attr(n, "inert") is not None:
                return None
            up = list(ancestors(n))
            if any(names[a] in CONTROLS or attr(a, "inert") is not None for a in up):
                return None
            if name in CONTROLS and (attr(n, "disabled") is not None or any(
                    names[a] == "FIELDSET" and attr(a, "disabled") is not None for a in up)):
                return None
            in_form = attr(n, "form") is not None or any(names[a] == "FORM" for a in up)
            if name == "INPUT":
                t = input_type(attr(n, "type"))
                if t in TEXT_TYPES:
                    if attr(n, "readonly") is not None:
                        return None
                    return TEXT_INPUT, RF_PASSWORD if t == "password" else 0
                if t in ("checkbox", "radio"):
                    return CHECKBOX, (RF_CHECKED if n in checked else 0) | (RF_RADIO if t == "radio" else 0)
                if t in BUTTON_TYPES:
                    return BUTTON, RF_SUBMIT if t in ("submit", "image") and in_form else 0
                return None
            if name == "TEXTAREA":
                return None if attr(n, "readonly") is not None else (TEXT_INPUT, RF_MULTILINE)
            if name == "SELECT":
                return None
            if link_of(n) >= 0:
                return None
            if name == "BUTTON":
                t = (attr(n, "type") or "submit").strip().lower()
                return BUTTON, RF_SUBMIT if t not in ("button", "reset") and in_form else 0
            if aria_true(attr(n, "aria-disabled")):
                return None
            if name == "SUMMARY":
                return BUTTON, 0
            if name == "LABEL":         # D-225: a label of a checkbox, radio button or button
                lk, why = label_kind(n)
                if lk is not None:
                    return lk
                if why == "disabled control":
                    return None         # never a region that would act on a disabled control
            rk = role_kind(role_of(attr(n, "role")), attr(n, "aria-checked"))     # D-195, D-215
            if rk is not None:
                return rk
            if s[S["cursor"]] == "pointer":
                p = next((a for a in up if a in style_of), -1)
                if p < 0 or style_of[p][S["cursor"]] != "pointer":
                    return BUTTON, 0
            return None

        def control(order, n, rect, clip, kind, flags):
            if not (0 <= n < len(bids)):
                return
            tn = self.targets.of(bids[n])
            if tn not in rinfo:
                if n_controls[0] >= MAX_CONTROL_REGIONS:
                    st["regions_dropped"] = st.get("regions_dropped", 0) + 1
                    return
                n_controls[0] += 1
                text = b""
                if kind == TEXT_INPUT:
                    v = values.get(n, "")
                    if flags & RF_PASSWORD:
                        fields[tn] = (flags, None)          # never sent, never compared
                    else:
                        text, more = field_text(v, flags & RF_MULTILINE, room[0])
                        flags |= more
                        room[0] -= len(text)
                        fields[tn] = (flags, value_key(v))
                rinfo[tn] = (kind, flags, text)
                c = label_ctl.get(n, -1)
                if 0 <= c < len(bids):      # D-225: the label's control, checked again before the click
                    targets[tn] = (bids[n], kind, None, {"control": bids[c]})
                    lab["with_regions"] += 1
                    lab_count(lab["kinds"], "radio" if flags & RF_RADIO else
                              "checkbox" if kind == CHECKBOX else "button")
                else:
                    targets[tn] = (bids[n], kind)
                target_dom[tn] = n
            if clip is not None:
                rect = intersect(clip, rect)
            if rect[2] > 0 and rect[3] > 0:
                regions.append((order, len(regions), tn, rect, rootof(n)))
        style_of = {}           # node index -> style list (strings)
        layout_of = {}          # node index -> first layout index
        for li, n in enumerate(lay["nodeIndex"]):
            if n not in layout_of:
                layout_of[n] = li
                style_of[n] = [strings[i] if i >= 0 else "" for i in lay["styles"][li]]
        # Overflow viewport propagation (CSS Overflow 3 §3.3): the root element's overflow applies to
        # the viewport, and, when the root's is visible, the body's does instead; the element it came
        # from then has a used value of visible, whatever its computed style says. Neither clips the
        # page's content (a body of height 0 with overflow: auto, as on YouTube, would hide it all).
        to_viewport = set()
        root = next((n for n in range(min(len(names), len(parent))) if names[n] == "HTML"
                     and 0 <= parent[n] < len(names) and names[parent[n]] == "#document"), -1)
        if root >= 0:
            to_viewport.add(root)
            rs = style_of.get(root)
            if rs is None or (rs[S["overflow-x"]] in ("visible", "") and rs[S["overflow-y"]] in ("visible", "")):
                body = next((n for n in range(root + 1, len(names)) if names[n] == "BODY"
                             and n < len(parent) and parent[n] == root), -1)
                if body >= 0:
                    to_viewport.add(body)
        paint = lay.get("paintOrders") or [0] * len(lay["nodeIndex"])
        self.memo = {}
        doc_w, doc_h = doc.get("contentWidth", 0), doc.get("contentHeight", 0)
        from .bitmaps import Bitmaps, ShotSource
        bm = Bitmaps(self.source, self.policy, self.limits, self.store,
                     page_area=max(1.0, doc_w * doc_h), viewport=cap.get("viewport"),
                     natural=cap.get("natural"), strategy=self.strategy)
        bm.k0 = cap.get("layout")
        replaced_memo = {}          # node -> the node or one of its ancestors is replaced

        def replaced_or_inside(n):
            first, path = n, []
            while n >= 0 and n not in replaced_memo:
                path.append(n)
                n = parent[n] if n < len(parent) else -1
            res = replaced_memo[n] if n >= 0 else False
            for q in reversed(path):            # from the top down
                res = res or (q < len(names) and is_replaced(names[q]))
                replaced_memo[q] = res
            return replaced_memo[first] if first >= 0 else False

        def within_replaced(n):
            """True if a strict ancestor of node n is a replaced element: its content is
            in that element's bitmap (the shapes and text of an inline SVG)."""
            return replaced_or_inside(parent[n] if 0 <= n < len(parent) else -1)

        def owner(n):
            """The node a bitmap of node n is verified by (D-191 R1): n itself, or for a
            pseudo-element its element; strong if its live box is its snapshot box by
            construction (a text node, or a replaced element)."""
            a = n
            if 0 <= a < len(names) and names[a].startswith("::") and a < len(parent) and parent[a] >= 0:
                a = parent[a]
            if not (0 <= a < len(bids)) or a not in layout_of:
                return None
            return (a, bids[a], tuple(lay["bounds"][layout_of[a]]), names[a] == "#text" or is_replaced(names[a]))

        flat = {"count": 0, "kinds": {}, "translucent": 0, "transitions": 0, "animated": 0}

        def flat_state(kind, n):
            """D3 (log only): a bitmap whose captured pixels are one colour; whether node n or an
            ancestor is translucent, has a transition duration or names an animation (a likely
            sign of content not yet painted when the screenshot was taken)."""
            flat["count"] += 1
            flat["kinds"][kind] = flat["kinds"].get(kind, 0) + 1
            seen_t = seen_tr = seen_an = False
            a = n
            while 0 <= a < len(names):
                s_ = style_of.get(a)
                if s_ is not None and len(s_) == len(STYLE_PROPS):
                    seen_t = seen_t or s_[S["opacity"]] not in ("1", "")
                    seen_tr = seen_tr or any(d.strip() not in ("0s", "") for d in s_[S["transition-duration"]].split(","))
                    seen_an = seen_an or s_[S["animation-name"]] not in ("none", "")
                a = parent[a] if a < len(parent) else -1
            flat["translucent"] += seen_t
            flat["transitions"] += seen_tr
            flat["animated"] += seen_an

        drawn = []              # D-227: (kind, node, box, clip) of the bitmaps drawn (log only)

        def bitmap(kind, order, phase, x, y, w, h, clip, unavailable=False, node=None, seen=None):
            lr = rootof(node) if node is not None else -1

            def target(o):
                if o is not None:
                    if node is not None:
                        drawn.append((kind, node, (x, y, w, h), clip))
                    add(order, phase, o, clip, lr)
                    if seen is not None:
                        seen[node] = o          # D-214: the frame's image was drawn
                    if node is not None and o["image_id"] in bm.flat_keys:
                        flat_state(kind, node)
            return bm.request(kind, x, y, w, h, clip, target, unavailable=unavailable,
                              owner=owner(node) if node is not None else None, layer=lr if lr >= 0 else None)

        unloaded_attr = strings.index(UNLOADED_ATTR) if cap.get("unloaded") and UNLOADED_ATTR in strings else -1

        def unloaded(n):
            """Node n is an <img> marked as not loaded at the capture (C1)."""
            if unloaded_attr < 0 or n >= len(attrs):
                return False
            a = attrs[n]
            return any(a[i] == unloaded_attr for i in range(0, len(a) - 1, 2))

        def content_state(n):
            """(clip rect px or None, invisible) for the contents of node n."""
            if n < 0:
                return None, False
            if n in self.memo:
                return self.memo[n]
            clip, invisible = content_state(parent[n]) if n < len(parent) else (None, False)
            if n in layer_slot:         # a viewport-fixed root: ancestors' clips do not apply to it
                clip = vp_rect
            s = style_of.get(n)
            if s and s[S["opacity"]] in ("0",):
                invisible = True
            if s and n in layout_of and n not in to_viewport and (s[S["overflow-x"]] not in ("visible", "")
                                         or s[S["overflow-y"]] not in ("visible", "")):
                x, y, w, h = lay["bounds"][layout_of[n]]
                bt, br, bb, bl = (px(s[S[f"border-{k}-width"]]) for k in ("top", "right", "bottom", "left"))
                box = (x + bl, y + bt, max(0.0, w - bl - br), max(0.0, h - bt - bb))
                clip = intersect(clip, box) if clip else box
            if s and n in layout_of and s[S["position"]] in ("absolute", "fixed") \
                    and s[S["clip"]].startswith("rect("):
                # CSS 2 clip (used to hide content visually, as MathJax's copy for
                # screen readers): edges relative to the border box, "auto" = the edge
                x, y, w, h = lay["bounds"][layout_of[n]]
                parts = s[S["clip"]][5:].rstrip(")").replace(",", " ").split()
                if len(parts) == 4:
                    t, r, b, l = (None if v == "auto" else px(v) for v in parts)
                    t, l = 0.0 if t is None else t, 0.0 if l is None else l
                    r, b = w if r is None else r, h if b is None else b
                    box = (x + l, y + t, max(0.0, r - l), max(0.0, b - t))
                    clip = intersect(clip, box) if clip else box
            return clip, invisible

        clip_memo = {}

        def clips_text(n):
            """True if node n or an ancestor paints a background clipped to its text
            (background-clip: text with an image or a visible colour)."""
            path, res = [], False
            while 0 <= n < len(names):
                if n in clip_memo:
                    res = clip_memo[n]
                    break
                path.append(n)
                sn = style_of.get(n)
                if sn and "text" in sn[S["background-clip"]].split(", "):
                    bgc = rgba(sn[S["background-color"]])
                    if sn[S["background-image"]] not in ("none", "") or (bgc and bgc[3] > 0):
                        res = True
                        break
                n = parent[n] if n < len(parent) else -1
            for q in path:
                clip_memo[q] = res
            return res

        # document background (the root's, else the body's: CSS backgrounds 2.11.2)
        bg, bg_node = WHITE, None
        for n, name in enumerate(names):
            if name in ("HTML", "BODY") and n in style_of:
                c = rgba(style_of[n][S["background-color"]])
                if c and c[3] > 0:
                    bg, bg_node = over_white(c), n
                    break
        # Viewport-fixed layers (fixed layers, phase 1). The roots FIXED_JS marked become LAYER
        # objects (mode FIXED) when it is safe to: (a) every painted part of the root paints above
        # every part of the document it overlaps horizontally (the client draws layers above the
        # document), (b) none of it passes pointer events through (the client cannot), (c) it
        # shows within the viewport, (d) at most LAYERS_MAX of them; else the root stays in the
        # document, flattened at its place in the snapshot, as before (counted by reason). The
        # snapshot is taken at its scroll offset: a layer's children are normalised by it.
        fixed_info = cap.get("fixed") or {}
        fixed_attr = strings.index(FIXED_ATTR) if fixed_info.get("roots") and FIXED_ATTR in strings else -1
        fixed_token = fixed_info.get("token")
        layer_slot = {}         # root node -> layer slot (0-based, document order)
        fall = dict.fromkeys(LAYER_REASONS, 0)
        for k in ("ancestry", "topLayer", "cap", "marker"):
            fall[k] = fixed_info.get(k, 0)
        vp_ = cap.get("viewport") or {}
        sx_, sy_ = doc.get("scrollOffsetX", 0) or 0, doc.get("scrollOffsetY", 0) or 0
        vp_rect = (sx_, sy_, vp_.get("width", 0) or 0, vp_.get("height", 0) or 0)
        ext = {}                # layer slot -> (x0, y0, x1, y1) px of what it holds, snapshot coordinates
        root_memo = {}
        marked = set()
        layer_min = {}          # layer slot -> the lowest paint order of what it holds (where its LAYER goes)
        if fixed_attr >= 0 and fixed_token:
            # only an attribute with this capture's token is a mark, and only on a box that is fixed
            # in the snapshot's own styles and not inside a replaced element's bitmap
            for n, a in enumerate(attrs):
                if any(a[i] == fixed_attr and strings[a[i + 1]] == fixed_token for i in range(0, len(a) - 1, 2)):
                    if style_of.get(n, ("",) * len(STYLE_PROPS))[S["position"]] == "fixed" and not within_replaced(n):
                        marked.add(n)

        def root_node(n):
            """The nearest marked root that is node n or contains it, or -1."""
            path, res = [], -1
            while 0 <= n < len(names):
                if n in root_memo:
                    res = root_memo[n]
                    break
                path.append(n)
                if n in marked:
                    res = n
                    break
                n = parent[n] if n < len(parent) else -1
            for q in path:
                root_memo[q] = res
            return res

        def rootof(n):
            """The layer slot of node n's root, or -1: the document."""
            return layer_slot.get(root_node(n), -1) if layer_slot else -1

        def grow(slot, r):
            x0, y0, x1, y1 = r[0], r[1], r[0] + r[2], r[1] + r[3]
            e = ext.get(slot)
            ext[slot] = (x0, y0, x1, y1) if e is None else (min(e[0], x0), min(e[1], y0), max(e[2], x1), max(e[3], y1))

        def paints(n, li):
            """Node n's layout entry li paints something (an estimate of what becomes an object)."""
            s_ = style_of.get(n)
            if s_ is None or len(s_) < len(STYLE_PROPS) or s_[S["visibility"]] != "visible" or s_[S["opacity"]] == "0":
                return False
            if lay["text"][li] >= 0:        # any box with text: a text node, a pseudo-element's text
                return True
            name = names[n]
            if name.startswith("#"):
                return False
            if is_replaced(name) or name in CONTROLS:
                return True
            fill = rgba(s_[S["background-color"]])
            if fill is None or fill[3] > 0 or s_[S["background-image"]] not in ("none", ""):
                return True
            return any(px(s_[S[f"border-{k}-width"]]) > 0 and s_[S[f"border-{k}-style"]] not in ("none", "hidden")
                       for k in ("top", "right", "bottom", "left"))

        def plan_layers():
            roots = sorted(marked)
            if isinstance(self.source, ShotSource) or getattr(self.source, "method", "viewport") != "viewport":
                # pixels from a full-page screenshot or beyond the viewport cannot leave a layer out
                fall["source"] += len(roots)
                return
            if not (vp_rect[2] > 0 and vp_rect[3] > 0):
                fall["offscreen"] += len(roots)
                return
            shadow_nodes = set(rare("shadowRootType")[0])      # the nodes inside shadow trees

            def slotted(r):
                """Root r is light DOM content assigned to a slot: the snapshot puts it under the
                <slot> of a shadow tree, whose own ancestors it was not checked against."""
                if r in shadow_nodes:
                    return False
                a = parent[r] if r < len(parent) else -1
                while 0 <= a < len(names):
                    if a in shadow_nodes:
                        return True
                    a = parent[a] if a < len(parent) else -1
                return False
            from array import array
            pool = (array("q"), array("d"), array("d"))      # the document's parts: paint, x0, x1
            part, none_ptr, box = {}, set(), {}      # parts per root: (paint, x0, x1)
            for li, n in enumerate(lay["nodeIndex"]):
                if n >= len(names) or n not in style_of:
                    continue
                x, y, w, h = lay["bounds"][li]
                if w <= 0 or h <= 0:
                    continue
                s_ = style_of[n]
                drawn = paints(n, li)
                # a positioned box that receives pointer events hides what lies under it (D-200): a
                # part of the document over a layer's content, painted or not
                if not (drawn or (len(s_) == len(STYLE_PROPS) and s_[S["visibility"]] == "visible"
                                  and s_[S["pointer-events"]] != "none"
                                  and s_[S["position"]] in ("absolute", "fixed", "sticky")
                                  and attr(n, "inert") is None
                                  and not any(attr(q, "inert") is not None for q in ancestors(n)))):
                    continue
                r = root_node(n)
                if r < 0:
                    pool[0].append(paint[li])
                    pool[1].append(x)
                    pool[2].append(x + w)
                    continue
                part.setdefault(r, []).append((paint[li], x, x + w))
                if drawn:
                    b = box.get(r)
                    box[r] = (x, y, x + w, y + h) if b is None else (min(b[0], x), min(b[1], y), max(b[2], x + w),
                                                                    max(b[3], y + h))
                    if s_[S["pointer-events"]] == "none":
                        none_ptr.add(r)
            cand = []
            for r in roots:
                b = box.get(r)
                if slotted(r):
                    fall["shadow"] += 1
                elif b is None:
                    fall["empty"] += 1
                elif r in none_ptr:
                    fall["pointer"] += 1
                elif min(b[2], vp_rect[0] + vp_rect[2]) <= max(b[0], vp_rect[0]) \
                        or min(b[3], vp_rect[1] + vp_rect[3]) <= max(b[1], vp_rect[1]):
                    fall["offscreen"] += 1
                else:
                    cand.append(r)
            if not cand:
                return
            import numpy as np

            def runs_of(r, low):
                """[(x0, x1, paint)] of root r's parts: x ranges merged where they overlap, then into
                at most RUNS_MAX by grouping neighbours; paint the lowest of a run (low: what a layer
                must exceed) or the highest (what lies in the document). Each loses detail only
                towards more fallbacks."""
                out_ = []
                pick = min if low else max
                for p_, a, b in sorted(part[r], key=lambda e: e[1]):
                    if out_ and a < out_[-1][1]:
                        out_[-1] = (out_[-1][0], max(out_[-1][1], b), pick(out_[-1][2], p_))
                    else:
                        out_.append((a, b, p_))
                if len(out_) > RUNS_MAX:
                    k = -(-len(out_) // RUNS_MAX)
                    out_ = [(g[0][0], max(e[1] for e in g), pick(e[2] for e in g))
                            for g in (out_[i:i + k] for i in range(0, len(out_), k))]
                return out_
            lowest = {r: min(e[0] for e in part[r]) for r in cand}
            # at most LAYERS_MAX roots are weighed; those that paint highest are kept: what is left
            # below them in the document cannot cover them
            if len(cand) > LAYERS_MAX:
                keep = set(sorted(cand, key=lambda r: (lowest[r], r))[-LAYERS_MAX:])
                fall["cap"] += len(cand) - len(keep)
                gone_ = [r for r in cand if r not in keep]
                cand = [r for r in cand if r in keep]
            else:
                gone_ = []
            # roots that fell back before the weighing (slotted, empty, pointer-events none,
            # offscreen) are document content too: what they paint or catch above a root counts
            early = set(cand) | set(gone_)
            gone_ += [r for r in roots if r not in early and r in part]
            runs = {r: runs_of(r, True) for r in cand}
            low_all = min(e[2] for r in cand for e in runs[r])
            pp = np.frombuffer(pool[0], dtype=np.int64) if len(pool[0]) else np.zeros(0, dtype=np.int64)
            keep_pool = pp >= low_all           # the rest lies below every root: nothing to compare
            pa = pp[keep_pool]
            xa0 = np.frombuffer(pool[1], dtype=np.float64)[keep_pool] if len(pp) else np.zeros(0)
            xa1 = np.frombuffer(pool[2], dtype=np.float64)[keep_pool] if len(pp) else np.zeros(0)

            def add_pool(roots_):
                ps, x0s, x1s = [], [], []
                for r in roots_:
                    for a, b, p_ in runs_of(r, False):
                        ps.append(p_)
                        x0s.append(a)
                        x1s.append(b)
                return (np.array(ps, dtype=np.int64), np.array(x0s, dtype=np.float64),
                        np.array(x1s, dtype=np.float64))
            if gone_:
                e = add_pool(gone_)
                pa, xa0, xa1 = np.concatenate([pa, e[0]]), np.concatenate([xa0, e[1]]), np.concatenate([xa1, e[2]])
            layered = list(cand)
            # each round compares the roots left with what was added to the document since they
            # were last compared (at first all of it); a root that paints below any part of it
            # overlapping it joins the document too
            while layered:
                gone = [r for r in layered
                        if any(bool(((xa0 < x1) & (xa1 > x0) & (pa >= p_)).any()) for x0, x1, p_ in runs[r])]
                if not gone:
                    break
                fall["paint"] += len(gone)
                layered = [r for r in layered if r not in gone]
                pa, xa0, xa1 = add_pool(gone)
            layered.sort()
            for r in layered:
                layer_min[len(layer_slot)] = lowest[r]
                layer_slot[r] = len(layer_slot)

        if marked:
            plan_layers()
        objs = []       # (paint order, phase, seq, object, layer slot)
        seq = 0

        def add(order, phase, o, clip, lr=-1, box=None):
            """lr: the layer slot of the object's viewport-fixed root, or -1 (the document); box:
            what it covers (x, y, w, h) px, for a TEXT (a RECT and a DRAW_IMAGE give theirs)."""
            nonlocal seq
            if lr >= 0 and box is None:
                box = tuple(v / 64 for v in (o["bounds"] if o["op"] == P().RECT else o["dest"]))
            if clip is not None:
                if clip[2] <= 0 or clip[3] <= 0:
                    st["clipped_out"] += 1
                    return
                if lr >= 0 and clip == vp_rect and intersect(vp_rect, box) == tuple(float(v) for v in box):
                    clip = None             # a layer's object wholly within the viewport needs no clip
            if clip is not None:
                o["clip"] = (fx(clip[0]), fx(clip[1]), fx(clip[2]), fx(clip[3]))
                o["header_flags"] = 1
            else:
                o["clip"], o["header_flags"] = None, 0
            o["parent_id"] = 0
            if lr >= 0:
                grow(lr, intersect(clip, box) if clip is not None else box)
            objs.append((order, phase, seq, o, lr))
            seq += 1

        # frames (D-212): which frame elements have their document in this snapshot (same process);
        # a cross-site frame in its own process (or not loaded yet) has none
        in_snapshot = set(rare("contentDocumentIndex")[0])
        vp_info = cap.get("viewport") or {}

        def frame_info(n, box):
            src = attr(n, "src")
            if attr(n, "srcdoc") is not None:
                host = "srcdoc"
            elif not src or not src.strip():
                host = "none"
            else:
                try:
                    host = urlsplit(urljoin(announced, src.strip())).hostname or urlsplit(src.strip()).scheme or "?"
                except ValueError:
                    host = "?"
            x_, y_, w_, h_ = box
            return {"tag": names[n].lower(), "host": host, "box": tuple(round(v) for v in box),
                    "in_snapshot": n in in_snapshot,
                    "in_view": x_ < vp_info.get("width", 0) and y_ < vp_info.get("height", 0) and x_ + w_ > 0 and y_ + h_ > 0,
                    "lazy": (attr(n, "loading") or "").strip().lower() == "lazy"}

        # D2 (log only): boxes with a computed background-image, which the conversion does not draw
        # unless the box is itself a bitmap. Counts, kinds and element names from a fixed set only.
        bgc = {"boxes": 0, "in_view": 0, "pseudo": 0, "layers": {}, "in_bitmap": 0, "text_clip": 0,
               "candidates": 0, "by_element": {}, "area": 0}
        bg_kinds, bg_boxes, bg_t = {}, {}, [0.0]
        bg_cand = {}            # node -> (layout index, paint order, clip, visible box): D-223

        def bg_census(n, li, s, box, clip):
            t0 = time.perf_counter()
            v = s[S["background-image"]]
            lk = bg_kinds.get(v)
            if lk is None:
                lk = bg_kinds[v] = bg_layers(v)
            if lk:
                name = names[n]
                bgc["boxes"] += 1
                for k in lk:
                    bgc["layers"][k] = bgc["layers"].get(k, 0) + 1
                pseudo = name.startswith("::")
                bgc["pseudo"] += pseudo
                vis = intersect(clip, box) if clip is not None else box
                if vp_rect[2] > 0 and vp_rect[3] > 0:
                    iv = intersect(vp_rect, vis)
                    bgc["in_view"] += iv[2] > 0 and iv[3] > 0
                if is_replaced(name) or (self.interaction and name in ("INPUT", "TEXTAREA", "SELECT")):
                    bgc["in_bitmap"] += 1       # its bitmap is Chromium's pixels, background included
                elif "text" in s[S["background-clip"]].split(", "):
                    bgc["text_clip"] += 1       # drawn with its text, or not, by the text code
                else:
                    bgc["candidates"] += 1
                    b = name if name in BG_NAMES else ("other pseudo" if pseudo else "other")
                    bgc["by_element"][b] = bgc["by_element"].get(b, 0) + 1
                    bgc["area"] += int(max(0, vis[2]) * max(0, vis[3]))
                    bg_boxes[n] = box
                    bg_cand[n] = (li, paint[li], clip, vis)
            bg_t[0] += time.perf_counter() - t0

        rect_of = {}            # node -> its RECT object, if any (D-224 may fill it)
        # element boxes: backgrounds, borders, replaced content
        for li, n in enumerate(lay["nodeIndex"]):
            if layout_of.get(n) != li or n >= len(names) or not names[n] or names[n].startswith("#"):
                continue
            if within_replaced(n):
                continue
            s = style_of[n]
            x, y, w, h = lay["bounds"][li]
            if w <= 0 or h <= 0 or x + w <= 0 or y + h <= 0 or x >= doc_w or y >= doc_h:
                continue
            clip, invisible = content_state(parent[n] if n < len(parent) else -1)
            lr = rootof(n)
            if lr >= 0 and n in layer_slot:     # the root itself: its own clip is the viewport
                clip = vp_rect
            if s[S["visibility"]] == "visible" and s[S["pointer-events"]] != "none" \
                    and s[S["position"]] in ("absolute", "fixed", "sticky") \
                    and attr(n, "inert") is None and not any(attr(q, "inert") is not None for q in ancestors(n)):
                # a positioned box drawn over a region receives its clicks, also when it is
                # transparent or has opacity 0 (D-200): the region is hidden where it covers it,
                # unless the box is the target's own or inside it (a stretched link's ::after)
                cover = intersect(clip, (x, y, w, h)) if clip else (x, y, w, h)
                if cover[2] > 0 and cover[3] > 0:
                    blockers.append((paint[li], cover, n, lr))
            if invisible or s[S["visibility"]] != "visible" or s[S["opacity"]] == "0":
                if names[n] in FRAME_HOSTS:
                    frame_state[n] = "hidden"
                if self.interaction and click_control(n):      # D-225, log only
                    lab_count(lab["invisible_controls"], "hidden" if s[S["visibility"]] != "visible"
                              else "opacity 0")
                continue
            if self.interaction and w * h <= TINY_CONTROL_PX and click_control(n):
                lab_count(lab["invisible_controls"], "tiny")
            if clip is not None:
                vis = intersect(clip, (x, y, w, h))
                if vis[2] <= 0 or vis[3] <= 0:
                    st["clipped_out"] += 1
                    if names[n] in FRAME_HOSTS:
                        frame_state[n] = "clipped"
                    continue
            order = paint[li]
            if s[S["background-image"]] not in ("none", ""):
                bg_census(n, li, s, (x, y, w, h), clip)
            if is_replaced(names[n]) or (names[n] == "A" and s[S["display"]] != "inline"):
                region(order, n, (x, y, w, h), clip, s)
            ik = interactive_kind(n, s) if self.interaction else None
            if ik:
                control(order, n, (x, y, w, h), clip, *ik)
            fill = rgba(s[S["background-color"]])
            if fill is None:
                st["unknown_colors"] += 1
            borders, any_border = [], False
            for k in ("top", "right", "bottom", "left"):
                bw, bs = px(s[S[f"border-{k}-width"]]), s[S[f"border-{k}-style"]]
                bc = rgba(s[S[f"border-{k}-color"]])
                style = {"none": 0, "hidden": 0, "dashed": 2, "dotted": 3}.get(bs, 1)
                if bw <= 0 or style == 0 or bc is None or bc[3] == 0:
                    borders.append((0, 0, (0, 0, 0)))
                else:
                    borders.append((fx(bw), style, over_white(bc)))
                    any_border = True
            has_fill = fill is not None and fill[3] > 0 and n != bg_node \
                and "text" not in s[S["background-clip"]].split(", ")   # painted in its text
            if has_fill and (s[S["mask-image"]] not in ("none", "") or s[S["-webkit-mask-image"]] not in ("none", "")):
                # a color shaped by a mask (icons): a bitmap when small, else not drawn
                has_fill = False
                if not (w <= ICON_MAX and h <= ICON_MAX and bitmap("mask", order, 1, x, y, w, h, clip, node=n)):
                    st["masked"] += 1
            if has_fill or any_border:
                rect_of[n] = {"op": P().RECT, "bounds": (fx(x), fx(y), fx(w), fx(h)),
                              "flags": 1 if has_fill else 0,
                              "fill": over_white(fill) if has_fill else (0, 0, 0), "borders": borders}
                add(order, 0, rect_of[n], clip, lr)
                st["rects"] += 1
            if is_replaced(names[n]):
                bitmap(names[n].lower(), order, 1, x, y, w, h, clip,
                       unavailable=names[n] == "IMG" and unloaded(n), node=n)
            elif names[n] in FRAME_ELEMENTS:
                info = frame_info(n, (x, y, w, h))
                d = self.frame_decision(info)
                if d not in ("show", "placeholder", "omit"):
                    raise ValueError(f"frame decision: {d!r}")
                if d == "omit":
                    frame_state[n] = "omitted"
                else:
                    ok = bitmap("frame", order, 1, x, y, w, h, clip, unavailable=d == "placeholder", node=n,
                                seen=frame_seen if d == "show" else None)
                    frame_state[n] = ("asked" if d == "show" else "placeholder") if ok else "no box"
                    if ok and d == "show":
                        frame_at[n] = (order, clip, lr, (x, y, w, h))
            elif names[n] in FRAME_HOSTS:
                frame_state[n] = "not shown"     # <object>, <embed>: not covered by D-212
            elif self.interaction and names[n] in ("INPUT", "TEXTAREA", "SELECT") \
                    and not (names[n] == "INPUT" and input_type(attr(n, "type")) == "hidden"):
                # the browser's own drawing of the control: its value (password fields
                # masked by the browser), checkmark or radio dot (D9-INTERACTION 3.2)
                bitmap("control", order, 1, x, y, w, h, clip, node=n)
        if bg_boxes:
            # D2: does anything inside a box whose background image is not drawn paint over it (its
            # text, child boxes, pseudo-elements)? Each painting layout entry is checked against its
            # nearest such ancestor only; that ancestor itself paints, so the outer ones are covered
            # in turn. One pass, ancestor lookups memoised.
            t0 = time.perf_counter()
            near, with_content = {}, set()

            def bg_owner(m):
                path, res = [], -1
                while 0 <= m < len(names):
                    if m in near:
                        res = near[m]
                        break
                    path.append(m)
                    if m in bg_boxes:
                        res = m
                        break
                    m = parent[m] if m < len(parent) else -1
                for q in path:
                    near[q] = res
                return res

            for li, n in enumerate(lay["nodeIndex"]):
                if not (0 <= n < len(parent)) or within_replaced(n) or not paints(n, li):
                    continue
                q = bg_owner(parent[n])
                if q < 0 or q in with_content:
                    continue
                v = intersect(bg_boxes[q], lay["bounds"][li])
                if v[2] > 0 and v[3] > 0:
                    with_content.add(q)
            bgc["with_content"] = len(with_content)
            bg_t[0] += time.perf_counter() - t0
        bgc["bare"] = bgc["candidates"] - bgc.get("with_content", 0)
        bgc.setdefault("with_content", 0)
        bgc["ms"] = round(bg_t[0] * 1000, 1)
        st["bg_images"] = bgc
        # D-223: background bitmaps for bare boxes. A candidate is drawn from Chromium's pixels only
        # when no layout entry painted at or after it overlaps its visible box: neither its own
        # content nor any other element (a crop holds whatever was painted there). Entries of another
        # viewport-fixed layer are left out: they are faded while the box's tiles are taken. Equal
        # paint orders count as over it. The caps apply top to bottom before anything is captured.
        bgr = {"candidates": len(bg_cand), "eligible": 0, "requested": 0, "px": 0, "excluded": {}}
        bg_why = {}             # candidate node -> why it is not a background bitmap (D-224)
        if bg_cand:
            t0 = time.perf_counter()

            def excl(why, q=None):
                bgr["excluded"][why] = bgr["excluded"].get(why, 0) + 1
                if q is not None:
                    bg_why[q] = why

            pending = {}
            for q, (li_q, o_q, clip_q, vis_q) in bg_cand.items():
                name, s_q = names[q], style_of[q]
                if not BACKGROUNDS:
                    excl("off")
                elif name in ("HTML", "BODY"):
                    excl("root")
                elif name in FRAME_HOSTS:
                    excl("frame host")
                elif "fixed" in (a.strip() for a in s_q[S["background-attachment"]].split(",")):
                    excl("fixed attachment")
                elif round(vis_q[2]) < BG_MIN_PX or round(vis_q[3]) < BG_MIN_PX:
                    excl("small")
                elif not lay.get("paintOrders"):
                    excl("no paint order")
                else:
                    pending[q] = (li_q, o_q, clip_q, vis_q, rootof(q))

            def cell_range(r):
                return (int(r[0] // BG_CELL), int((r[0] + r[2]) // BG_CELL),
                        int(r[1] // BG_CELL), int((r[1] + r[3]) // BG_CELL))

            cells = {}
            if pending:
                for v in pending.values():
                    x0c, x1c, y0c, y1c = cell_range(v[3])
                    for cx in range(x0c, x1c + 1):
                        for cy in range(y0c, y1c + 1):
                            cells[(cx, cy)] = []
                lowest = min(v[1] for v in pending.values())
                for li, n in enumerate(lay["nodeIndex"]):
                    if paint[li] < lowest or not (0 <= n < len(parent)) or within_replaced(n) or not paints(n, li):
                        continue
                    clip_e, inv = content_state(parent[n])
                    if inv:
                        continue
                    r = lay["bounds"][li] if clip_e is None else intersect(clip_e, lay["bounds"][li])
                    if r[2] <= 0 or r[3] <= 0:
                        continue
                    e = (n, paint[li], r)
                    x0c, x1c, y0c, y1c = cell_range(r)
                    if (x1c - x0c + 1) * (y1c - y0c + 1) > len(cells):     # a large entry: the candidates' cells
                        for (cx, cy), lst in cells.items():
                            if x0c <= cx <= x1c and y0c <= cy <= y1c:
                                lst.append(e)
                    else:
                        for cx in range(x0c, x1c + 1):
                            for cy in range(y0c, y1c + 1):
                                lst = cells.get((cx, cy))
                                if lst is not None:
                                    lst.append(e)

            def inside(n, q):
                n = parent[n] if 0 <= n < len(parent) else -1
                while 0 <= n < len(names):
                    if n == q:
                        return True
                    n = parent[n] if n < len(parent) else -1
                return False

            # the capture bound: the viewport-height bands the other bitmaps already need (requested in
            # the element pass above); background bitmaps may add BG_NEW_BANDS more, top to bottom
            vh = vp_rect[3] if vp_rect[3] > 0 else 768

            def bands(y0, y1):
                return set(range(int(max(0, y0) // vh), int(max(0, y1 - 1) // vh) + 1))

            needed, added = set(), set()
            for r in bm.requests:
                needed |= bands(r[4][1], r[4][3])
            for q in sorted(pending, key=lambda q: (pending[q][3][1], pending[q][3][0], q)):
                li_q, o_q, clip_q, vis_q, lr_q = pending[q]
                hit, x0c, x1c, y0c, y1c = None, *cell_range(vis_q)
                for cx in range(x0c, x1c + 1):
                    for cy in range(y0c, y1c + 1):
                        for n, o, r in cells.get((cx, cy), ()):
                            if n == q or o < o_q:
                                continue
                            lr_e = rootof(n)
                            if lr_e >= 0 and lr_e != lr_q:
                                continue
                            v = intersect(vis_q, r)
                            if v[2] > 0 and v[3] > 0:
                                hit = n
                                break
                        if hit is not None:
                            break
                    if hit is not None:
                        break
                if hit is not None:
                    excl("content over it" if inside(hit, q) else "overlapped", q)
                    continue
                bgr["eligible"] += 1
                px_ = max(0, round(vis_q[0] + vis_q[2]) - round(vis_q[0])) * max(0, round(vis_q[1] + vis_q[3]) - round(vis_q[1]))
                if bgr["requested"] >= BG_MAX:
                    excl("cap count")
                    continue
                if bgr["px"] + px_ > BG_PX_MAX:
                    excl("cap pixels")
                    continue
                new = bands(vis_q[1], vis_q[1] + vis_q[3]) - needed
                if len(added | new) > BG_NEW_BANDS:
                    excl("cap capture")
                    continue
                x, y, w, h = lay["bounds"][li_q]
                if bitmap("background", o_q, 0, x, y, w, h, clip_q, node=q):
                    bgr["requested"] += 1
                    bgr["px"] += px_
                    added |= new
                else:
                    excl("not requested")       # no pixel box, or more than half the page
            bgr["ms"] = round((time.perf_counter() - t0) * 1000, 1)
        st["bg_render"] = bgr
        st["bg_fill"] = self.readability_fill(bg_why, bg_cand, names, parent, style_of, lay, paint, rect_of,
                                              content_state, rootof, add, rgba, bg, st)
        # text boxes
        def run_text(k, li):
            """(styles, raw text, body, face, size, kept) of text box k, or None if it has
            no text. body: white space collapsed as the style says, text-transform
            applied. kept: spaces and tabs are preserved (white-space-collapse): they are
            content, at the box's edges too. Chromium makes each such tab a box of its
            own, sized by tab-size; a box of white space alone draws nothing, and the
            next box has its own position."""
            ti = lay["text"][li]
            if ti < 0:
                return None
            s = [strings[i] if i >= 0 else "" for i in lay["styles"][li]]
            raw = utf16_slice(strings[ti], tb["start"][k], tb["length"][k])
            wsc = s[S["white-space-collapse"]]
            kept = wsc in PRESERVED if wsc else s[S["white-space"]] in ("pre", "pre-wrap", "break-spaces")
            if kept:
                body = raw.strip("\n\r\f")
                if not body.strip(HTML_WS):
                    return None
            else:
                body = raw.strip(HTML_WS)
                if not body:
                    return None
                body = WS_RUN.sub(" ", body)
            tt = s[S["text-transform"]]
            body = body.upper() if tt == "uppercase" else body.lower() if tt == "lowercase" else body
            face = self.fonts.face(s[S["font-family"]], s[S["font-weight"]], s[S["font-style"]])
            return s, raw, body, face, size_key(px(s[S["font-size"]])), kept

        # characters Chromium drew from another font: measured once for the page
        need = set()
        for k, li in enumerate(tb["layoutIndex"]):
            r = run_text(k, li)
            if r is None or r[3] is None or r[4] <= 0:
                continue
            kind, bold, italic, ttf = r[3]
            cf = canvas_font(kind, bold, italic, r[4])
            items = classify(r[2])
            for c, how, _, _ in items:
                if how == "text" and len(c) == 1 and ttf.advance(ord(c), r[4]) is None:
                    need.add((cf, c))
            need.update((cf, text) for text, _, _ in glyph_spans(items).values())
        meas = self.measure(cap, need) if need else {}
        st["measured_chars"] = len(need)

        fonts, font_ids = {}, {}
        for k, li in enumerate(tb["layoutIndex"]):
            r = run_text(k, li)
            if r is None:
                continue
            # HTML white space only (HTML_WS): a no-break or thin space is content
            s, raw, body, face, size, kept = r
            n = lay["nodeIndex"][li]
            x, y, w, h = tb["bounds"][k]
            if within_replaced(n):
                st["replaced_text"] = st.get("replaced_text", 0) + 1
                continue
            clip, invisible = content_state(parent[n] if n < len(parent) else -1)
            if invisible or s[S["visibility"]] != "visible":
                continue
            if clip is not None and (clip[2] <= 0 or clip[3] <= 0):
                st["clipped_out"] += 1          # e.g. text kept for screen readers only
                continue
            region(paint[li], n, (x, y, w, h), clip, s)
            # glyphs are filled with -webkit-text-fill-color (its computed value is the
            # color when not set). Fully transparent glyphs show only what is drawn with
            # them: a stroke (drawn here as solid glyphs in the stroke colour), a
            # background clipped to the text or a shadow (Chromium's pixels), or nothing.
            # The link region stays: the text is still clickable.
            tcol = rgba(s[S["-webkit-text-fill-color"]]) or rgba(s[S["color"]])
            if tcol is None:
                st["unknown_colors"] += 1
                tcol = (0, 0, 0, 1)
            if tcol[3] <= 0:
                sc = rgba(s[S["-webkit-text-stroke-color"]])
                shadow = rgba(leading_color(s[S["text-shadow"]]))
                if px(s[S["-webkit-text-stroke-width"]]) > 0 and sc and sc[3] > 0:
                    tcol = sc
                    st["stroke_text"] += 1
                elif clips_text(n) or (shadow and shadow[3] > 0):
                    if bitmap("effect", paint[li], 2, x, y, w, h, clip, node=n):
                        st["effect_text"] += 1
                        continue
                    alt = rgba(s[S["color"]])     # no bitmap: the color, if visible
                    if not (alt and alt[3] > 0):
                        st["transparent_text"] += 1
                        continue
                    tcol = alt
                else:
                    st["transparent_text"] += 1
                    continue
            if face is None:
                # a font the mapping left alone (an icon font, or a page font it did not
                # reach): one line of it as a bitmap, else left out
                if not (h <= ICON_MAX and bitmap("font", paint[li], 2, x, y, w, h, clip, node=n)):
                    st["icon_runs"] += 1
                continue
            kind, bold, italic, ttf = face
            fid = client_face(self.face_info, kind, bold, italic)
            if fid is None:
                st["no_face_runs"] += 1
                continue
            if size <= 0:
                continue
            cfont = canvas_font(kind, bold, italic, size)
            deco = s[S["text-decoration-line"]]
            decoration = (1 if "underline" in deco else 0) | (2 if "line-through" in deco else 0)
            key = (fid, fx(size), 0, decoration)
            if key not in font_ids:
                font_ids[key] = len(font_ids) + 1
                fonts[font_ids[key]] = key
            ls, wsp = px(s[S["letter-spacing"]]), px(s[S["word-spacing"]])
            q = ttf.advance(ord("?"), size) or size / 2
            # one byte and one advance per drawn cluster (browsing/chars.py); the advance
            # is the original character's, so substitutions do not move the layout
            advs, data, missing, glyphs, variants = [], bytearray(), [], [], []
            ink, shifts = {}, {}
            items = classify(body, at_end=k + 1 < len(tb["layoutIndex"]) and tb["layoutIndex"][k + 1] == li)
            gspans, span_seen = glyph_spans(items), set()
            for ii, (c, how, b, variant) in enumerate(items):
                if how == "drop":
                    st["dropped_chars"] += 1
                    continue
                a = ttf.advance(ord(c[0]), size) if len(c) == 1 or how == "text" else None
                if c == "\t":
                    a = None        # a preserved tab within a box: its share of the box width
                m = None
                if how == "glyph":
                    # a run of glyphs: measured as one string, its width shared by its
                    # glyphs (the run is one bitmap); its ink box kept at its start
                    text, n_g, first = gspans[ii]
                    m = meas.get((cfont, text))
                    if m:
                        a = m[0] / n_g
                        if first not in span_seen:
                            ink[len(advs)] = m
                        span_seen.add(first)
                else:
                    m = meas.get((cfont, c))
                    if a is None and m:
                        a = m[0]
                if a is None:
                    missing.append(len(advs))
                if how == "glyph":
                    glyphs.append(len(advs))
                    b = b" "
                elif b != c.encode("cp1252", "replace") and c not in "\t\n\r":
                    st["compat_chars" if variant is None else "math_letters"] += 1
                    # the replacement is centred in the original character's cell
                    rt = ttf
                    if variant:
                        rf = self.fonts.face(f"Liberation {variant[0]}", "700" if variant[1] else "400",
                                             "italic" if variant[2] else "normal")
                        rt = rf[3] if rf else ttf
                    ar = rt.advance(b[0] if b[0] < 128 else ord(b.decode("cp1252")), size)
                    if a is not None and ar is not None and b != b" ":
                        shifts[len(advs)] = (a - ar) / 2
                variants.append(variant)
                data += b
                advs.append((a if a is not None else q) + ls + (wsp if c in " \t\n\r" else 0))
            if not data:
                continue
            # A box's leading and trailing white space is either a rendered space (inside
            # a line) or collapsed (at a line edge). The box width tells which: the
            # combination closest to it is used, and the text starts after a rendered
            # leading space.
            sp = (ttf.advance(32, size) or 0) + ls + wsp
            lead_ws, trail_ws = (False, False) if kept else (raw[:1] in HTML_WS, raw[-1:] in HTML_WS)
            core = sum(advs)
            lead = 0.0
            if s[S["text-align"]] == "justify":
                spaces = sum(1 for i, c in enumerate(data) if c == 32 and i not in glyphs)
                extra = w - core
                if spaces and extra > 0.5:
                    advs = [a + (extra / spaces if c == 32 and i not in glyphs else 0)
                            for i, (a, c) in enumerate(zip(advs, data))]
            elif missing:
                # glyphs Chromium took from a fallback font: their advances are unknown
                # here; the box width gives their sum, spread evenly so that the
                # characters after them stay in place
                known = core - sum(advs[i] for i in missing)
                share = max(0.0, w - known) / len(missing)
                for i in missing:
                    advs[i] = share
                st["fallback_glyphs"] += len(missing)
            elif lead_ws or trail_ws:
                best = None
                for lw in ((0.0, sp) if lead_ws else (0.0,)):
                    for tw in ((0.0, sp) if trail_ws else (0.0,)):
                        d = abs(core + lw + tw - w)
                        if best is None or d < best[0]:
                            best = (d, lw)
                lead = best[1]
            for i, d in shifts.items():
                if i in missing:
                    continue
                if i == 0:
                    lead += d
                else:
                    advs[i - 1] += d
                advs[i] -= d
            # fxpos: positions accumulated in float, each quantized; advances are the
            # differences of quantized positions (PROTOCOL.md 2.4)
            pos, f = [], x + lead
            for a in advs:
                pos.append(fx(f))
                f += a
            pos.append(fx(f))
            adv_fx = [b - a for a, b in zip(pos, pos[1:])]
            baseline = fx(y + ttf.ascent_px(size))
            # mathematical letters are drawn in the face their name gives: the run is cut
            # where the face changes, each piece at its place in the run
            ids = []
            for v in variants:
                fid_v = client_face(self.face_info, v[0], v[1], v[2]) if v else None
                if fid_v is None:
                    ids.append(font_ids[key])
                    continue
                kv = (fid_v, fx(size), 0, decoration)
                if kv not in font_ids:
                    font_ids[kv] = len(font_ids) + 1
                    fonts[font_ids[kv]] = kv
                ids.append(font_ids[kv])
            texts = []
            i = 0
            while i < len(data):
                j = i + 1
                while j < len(data) and ids[j] == ids[i]:
                    j += 1
                seg = adv_fx[i:j]
                o = {"op": P().TEXT, "font_id": ids[i], "color": over_white(tcol), "x": pos[i],
                     "baseline": baseline, "flags": 2 if any(a < 0 or a > 65535 for a in seg) else 0,
                     "char_count": j - i, "text": bytes(data[i:j]), "advances": seg}
                add(paint[li], 2, o, clip, rootof(n), (x, y, w, h))
                texts += [(o, i)] * (j - i)
                i = j
            # characters without a windows-1252 form: Chromium's pixels at their place
            # (a space in the text), drawn before the run so that the native glyphs
            # around them stay on top; neighbours are one bitmap; "?" when no bitmap
            for g0, g1 in spans(glyphs):
                # the cells, grown to the ink Chromium drew where it was measured
                gx0, gx1, gy0, gy1 = pos[g0] / 64, pos[g1 + 1] / 64, y, y + h
                for gi in range(g0, g1 + 1):
                    if gi in ink:
                        _, il, ir, ia, idn = ink[gi]
                        gx0 = min(gx0, pos[gi] / 64 - min(il, size))
                        gx1 = max(gx1, pos[gi] / 64 + min(ir, 2 * size))
                        gy0 = min(gy0, baseline / 64 - min(ia, 2 * size))
                        gy1 = max(gy1, baseline / 64 + min(idn, size))

                def target(img, g0=g0, g1=g1, texts=texts, order=paint[li], clip=clip, lr=rootof(n)):
                    if img is not None:
                        add(order, 1, img, clip, lr)
                        return
                    for gi in range(g0, g1 + 1):
                        o, i0 = texts[gi]
                        t = bytearray(o["text"])
                        t[gi - i0] = 63
                        o["text"] = bytes(t)
                        st["replaced_chars"] += 1
                st["glyph_chars"] += g1 - g0 + 1
                if not bm.request("glyph", gx0, gy0, gx1 - gx0, gy1 - gy0, clip, target, owner=owner(n),
                                  layer=rootof(n) if rootof(n) >= 0 else None):
                    target(None)
            st["texts"] += len({id(o) for o, _ in texts})
            st["chars"] += len(data)
        if layer_slot and hasattr(self.source, "layer_roots"):
            # the live roots of the layers, for the bitmaps: layer tiles keep them, document tiles fade them
            self.source.snapshot_scroll = (sx_, sy_)
            self.source.layer_roots = [bids[r] if r < len(bids) else 0 for r in sorted(layer_slot, key=layer_slot.get)]
        self.images = bm.resolve()
        self.image_kinds = bm.kinds
        st.update(bm.stats)
        flat["checked"], flat["ms"] = bm.stats.get("flat_checked", 0), bm.stats.get("flat_ms", 0.0)
        st["flat_bitmaps"] = flat
        # D-223: what the background bitmaps cost: images made, shared by several boxes, bytes stored
        # on the server, bytes the client decodes, and the requests refused or lost (no placeholder)
        bgr["drawn"] = st["bitmap_kinds"].get("background", 0)
        keys = [k for k, kd in bm.kinds.items() if kd == "background" and k in self.images]
        cands = [self.images[k].candidate for k in keys if self.images[k].candidate is not None]
        bgr["images"] = len(keys)
        bgr["stored_bytes"] = sum(getattr(c, "stored_bytes", 0) for c in cands)
        bgr["encoded_bytes"] = sum(min((len(v) for v in (getattr(c, "forms", None) or {}).values()), default=0)
                                   for c in cands)        # the smallest form of each, as a client may get it
        bgr["decoded_bytes"] = sum(getattr(c, "s", 0) for c in cands)
        bgr["refused"] = dict(bm.stats.get("bg_refused") or {})
        fscan = cap.get("frame_scan")
        if fscan is not None and self.interaction:
            self.frame_regions(fscan, frame_at, frame_seen, bids, regions, rinfo, targets, target_dom, links,
                               n_controls, st)
        # the frame report (log only, D-212): every frame host of the main document, what became
        # of it, and whether its document was in the snapshot; host names only, never URLs (10.12 step 8)
        fr, listed = {}, []
        for n, name in enumerate(names):
            if name not in FRAME_HOSTS:
                continue
            state = frame_state.get(n, "no box")
            fr[state] = fr.get(state, 0) + 1
            if len(listed) < FRAME_LOG_MAX:
                li = layout_of.get(n)
                box = tuple(round(v) for v in lay["bounds"][li]) if li is not None else None
                i = frame_info(n, box or (0, 0, 0, 0))
                listed.append((i["tag"], i["host"], box, state, int(i["in_snapshot"]), int(bool(box) and i["in_view"]),
                               int(i["lazy"])))
        st["frames"] = {"mode": self.frames, "elements": sum(fr.values()), "states": fr,
                        "outside_snapshot": sum(1 for n, name in enumerate(names)
                                                if name in FRAME_ELEMENTS and n not in in_snapshot),
                        "listed": listed}
        objs.sort(key=lambda e: (e[0], e[1], e[2]))
        # Regions after everything drawn, in their content's paint order: the last region
        # containing a point is the topmost one. Adjacent boxes of one element on a line
        # are merged.
        # Blockers are indexed by bands of the page's height (D-200: the work is bounded on pages
        # with many positioned boxes), and a region cut into more than REGION_PARTS_MAX parts is
        # kept whole: the server's own hit test still decides each click (10.12 step 4).
        # Per layer (fixed layers): a layer's positioned boxes cut only its own regions, and the
        # document's regions are cut only by the document's boxes; a root that became a layer
        # cuts nothing of the document.
        visible = []
        bands = {}
        for i, (bo, b, bn, bl) in enumerate(blockers):
            for k in range(int(b[1]) // BLOCKER_BAND, int(b[1] + b[3]) // BLOCKER_BAND + 1):
                bands.setdefault((bl, k), []).append(i)
        owns_memo = {}

        def inside(bn, t):
            """Node bn is node t or inside it (a pseudo-element's parent is its element)."""
            key = (bn, t)
            if key not in owns_memo:
                q = bn
                while 0 <= q < len(names) and q != t:
                    q = parent[q] if q < len(parent) else -1
                owns_memo[key] = q == t
            return owns_memo[key]

        st["blockers"], st["regions_fragmented"] = len(blockers), 0
        for order, seq, lid, r, rl in sorted(regions):
            parts = [r]
            cand = sorted({i for k in range(int(r[1]) // BLOCKER_BAND, int(r[1] + r[3]) // BLOCKER_BAND + 1)
                           for i in bands.get((rl, k), ())})
            t = target_dom.get(lid, -1)
            for i in cand:
                bo, b, bn, _ = blockers[i]
                if bo > order and not inside(bn, t):
                    parts = [q for p in parts for q in subtract(p, b)]
                    if len(parts) > REGION_PARTS_MAX:
                        st["regions_fragmented"] += 1
                        parts = [r]
                        break
            st["regions_covered"] += 1 if not parts else 0
            visible += [(order, seq, lid, p, rl) for p in parts]
        merged = []
        for _, _, lid, r, rl in visible:
            if merged:
                pl, pr, pll = merged[-1]
                if pl == lid and pll == rl and abs(pr[1] - r[1]) < 0.5 and abs(pr[3] - r[3]) < 0.5 \
                        and -0.5 <= r[0] - (pr[0] + pr[2]) <= 2:
                    merged[-1] = (lid, (pr[0], pr[1], r[0] + r[2] - pr[0], pr[3]), rl)
                    continue
            merged.append((lid, r, rl))
        for _, r, rl in merged:
            if rl >= 0:
                grow(rl, r)
        # The objects in paint order; each layer's LAYER object at the lowest paint order of its root
        # (so a layer's rank among the layers is its root's, whatever became of its objects; a LAYER
        # precedes its children, 9.2), the children's coordinates normalised by the snapshot's scroll
        # offset (FIXED: a child at p is drawn at round(p), 9.6).
        sh = (fx(sx_), fx(sy_))
        out, tags, layer_of = [], [], {}

        def layer_object(slot):
            if slot not in layer_of:
                e = intersect((ext[slot][0], ext[slot][1], ext[slot][2] - ext[slot][0], ext[slot][3] - ext[slot][1]),
                              vp_rect)
                lo = {"op": P().LAYER, "bounds": (fx(e[0]) - sh[0], fx(e[1]) - sh[1], fx(e[2]), fx(e[3])), "mode": 1,
                      "sticky_top": 0, "limit_bottom": 0, "clip": None, "header_flags": 0, "parent_id": 0}
                layer_of[slot] = lo
                out.append(lo)
                tags.append(-1)

        def place(o, lr):
            if lr >= 0:
                layer_object(lr)
                shift(o, sh)
            out.append(o)
            tags.append(lr)
        pending = sorted(ext, key=lambda k: (layer_min.get(k, 0), k))
        for oo, _, _, o, lr in objs:
            while pending and layer_min.get(pending[0], 0) <= oo:
                layer_object(pending.pop(0))
            place(o, lr)
        for k in pending:
            layer_object(k)
        for tn, (x, y, w, h), rl in merged:
            kind, flags, text = rinfo[tn]
            place({"op": P().INTERACTIVE_REGION, "bounds": (fx(x), fx(y), fx(w), fx(h)),
                   "kind": kind, "action": TEXT_ENTRY if kind == TEXT_INPUT else REMOTE_CLICK,
                   "flags": flags, "target_node": tn, "text": text, "clip": None,
                   "header_flags": 0, "parent_id": 0}, rl)
        st["links"], st["regions"] = len(links), len(merged)
        st["controls"] = n_controls[0]
        st["labels"] = lab
        if self.interaction:
            # D-227 (log only): the drawn pictures whose centre lies in no region, and why; read
            # without touching the conversion's own counters (labels are read from their memo only)
            from types import SimpleNamespace
            from .noregion import static as noregion_static

            def nr_kind(k):
                if names[k] == "LABEL" and k not in label_memo:
                    return None
                s_ = style_of.get(k)
                return interactive_kind(k, s_ if s_ is not None and len(s_) == len(STYLE_PROPS) else neutral)
            other_scheme = st["links_other_scheme"]
            st["noregion"] = noregion_static(drawn, [r for _, r, _ in merged], SimpleNamespace(
                names=names, parent=parent, attr=attr, style=style_of.get, S=S, kind=nr_kind, link=link_of,
                role=lambda k: role_of(attr(k, "role")), bids=bids, vp=vp_rect))
            st["links_other_scheme"] = other_scheme
        for i, o in enumerate(out):
            o["object_id"], o["paint_order"] = i + 1, i
        for o, lr in zip(out, tags):
            if lr >= 0:
                o["parent_id"] = layer_of[lr]["object_id"]
        st["layers"], st["layered_objects"] = len(layer_of), sum(1 for lr in tags if lr >= 0)
        fall["empty"] += len(layer_slot) - len(layer_of)
        st["layer_fallbacks"] = {k: v for k, v in fall.items() if v}
        title = (cap.get("title") or "").encode("cp1252", "replace")[:255]
        anchors = fragment_targets(names, attrs, strings, layout_of, lay["bounds"])
        st["anchors"] = len(anchors)
        page = Page(announced, title, fx(max(doc_w, 1)), fx(max(doc_h, 1)), bg, fonts,
                    self.images, out, anchors)
        page.links = links      # target_node -> full URL, for CLICK
        page.fields = fields    # target_node -> (flags, value_key) of the text fields
        page.targets = targets  # target_node -> (backendNodeId, kind) of every region
        return page, st

    images = None
    page = None
    world = None

    def measure(self, cap, need):
        """{(font, cluster): [width, left, right, ascent, descent]} for the pairs in
        need, measured in the live page (prepare()) and kept in cap["measures"], so a
        stored capture converts the same way later; pairs that cannot be measured are
        absent (their advance is then taken from the box)."""
        got = cap.setdefault("measures", {})
        todo = sorted(need - got.keys())[:max(0, MEASURE_MAX - len(got))]
        if todo and self.page is not None:
            try:
                run = self.world.run if self.world is not None else self.page.evaluate
                for (f, t), m in zip(todo, run(MEASURE_JS, [list(p) for p in todo])):
                    if m and all(isinstance(v, (int, float)) for v in m):
                        got[(f, t)] = m
            except Exception:       # page gone: the box widths are used instead
                pass
        return got

    def prepare(self, cap, page=None, cdp=None, deadline=None, method="viewport", cancel=None):
        """Chooses where bitmap pixels come from, before to_page(): the capture's
        full-page screenshot if it has one, else the live page (band screenshots of
        the requested boxes only; the page must keep the snapshot's layout until
        to_page() returns), else none (no bitmaps)."""
        from .bitmaps import BandSource, ShotSource
        self.images = {}
        self.page = page
        if cdp is not None:
            from .world import World
            self.world = World.of(cdp)
        doc = cap["snapshot"]["documents"][0]
        if cap.get("screenshot"):
            from PIL import Image
            self.source = ShotSource(Image.open(io.BytesIO(cap["screenshot"])).convert("RGB"))
        elif page is not None:
            self.source = BandSource(page, int(math.ceil(doc.get("contentWidth", 0))),
                                     int(math.ceil(doc.get("contentHeight", 0))), cdp=cdp, method=method,
                                     viewport=cap.get("viewport"), deadline=deadline)
            self.source.cancel = cancel
        else:
            self.source = None


def display_url(url):
    """A URL as ASCII for display (INTERACTIVE_REGION.text): host in IDNA form, other
    non-ASCII characters percent-encoded, at most 1024 bytes."""
    try:
        p = urlsplit(url)
        host = p.hostname or ""
        try:
            host = host.encode("idna").decode("ascii")
        except UnicodeError:
            host = quote(host)
        netloc = host + (f":{p.port}" if p.port else "")
        url = urlunsplit((p.scheme, netloc, p.path, p.query, p.fragment))
    except ValueError:
        pass
    return quote(url, safe=":/?#[]@!$&'()*+,;=%~").encode("ascii")[:1024]


BLOCKER_BAND = 256         # px: the bands of the blockers' index (D-200)
REGION_PARTS_MAX = 64      # parts of one region cut by blockers, at most (else kept whole)


def subtract(r, b):
    """The parts of rectangle r outside rectangle b (at most four rectangles)."""
    i = intersect(r, b)
    if i[2] <= 0 or i[3] <= 0:
        return [r]
    x, y, w, h = r
    out = [(x, y, w, i[1] - y), (x, i[1] + i[3], w, y + h - i[1] - i[3]),
           (x, i[1], i[0] - x, i[3]), (i[0] + i[2], i[1], x + w - i[0] - i[2], i[3])]
    return [q for q in out if q[2] > 0.5 and q[3] > 0.5]


def shift(o, sh):
    """Moves object o (RECT, TEXT, DRAW_IMAGE or INTERACTIVE_REGION) by minus sh = (dx, dy) in fx,
    its clip too: the coordinates of a viewport-fixed layer's child (PROTOCOL.md 9.6, FIXED)."""
    dx, dy = sh
    op, p = o["op"], P()
    if op in (p.RECT, p.INTERACTIVE_REGION):
        b = o["bounds"]
        o["bounds"] = (b[0] - dx, b[1] - dy, b[2], b[3])
    elif op == p.TEXT:
        o["x"], o["baseline"] = o["x"] - dx, o["baseline"] - dy
    elif op == p.DRAW_IMAGE:
        d = o["dest"]
        o["dest"] = (d[0] - dx, d[1] - dy, d[2], d[3])
    c = o.get("clip")
    if c:
        o["clip"] = (c[0] - dx, c[1] - dy, c[2], c[3])


def intersect(a, b):
    x0, y0 = max(a[0], b[0]), max(a[1], b[1])
    x1, y1 = min(a[0] + a[2], b[0] + b[2]), min(a[1] + a[3], b[1] + b[3])
    return (x0, y0, max(0.0, x1 - x0), max(0.0, y1 - y0))


def pack(img, fmt, palette):
    """Pixel data of an RGB Pillow image in a protocol format (PROTOCOL.md 4.2): rows top
    to bottom, each padded to 4 bytes. Same result as swcore.encode_pixels, faster."""
    import numpy as np
    w, h = img.size
    bpp = {1: 8, 2: 16, 3: 16, 4: 24}[fmt]
    stride = (w * bpp + 31) // 32 * 4
    if fmt == 1:
        # exact nearest palette entry, first on ties (as swcore.encode_pixels)
        a = np.asarray(img, dtype=np.int32).reshape(-1, 3)
        uniq, inv = np.unique(a, axis=0, return_inverse=True)
        pal = np.asarray(palette, dtype=np.int32)
        best = np.empty(len(uniq), dtype=np.uint8)
        for i in range(0, len(uniq), 4096):
            d = ((uniq[i:i + 4096, None, :] - pal[None, :, :]) ** 2).sum(axis=2)
            best[i:i + 4096] = d.argmin(axis=1)
        rows = best[inv.reshape(-1)].reshape(h, w)
    else:
        a = np.asarray(img, dtype=np.uint16)
        r, g, b = a[..., 0], a[..., 1], a[..., 2]
        if fmt == 2:
            rows = ((r >> 3) << 10 | (g >> 3) << 5 | (b >> 3)).astype("<u2").view(np.uint8).reshape(h, w * 2)
        elif fmt == 3:
            rows = ((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)).astype("<u2").view(np.uint8).reshape(h, w * 2)
        else:
            rows = np.asarray(img, dtype=np.uint8)[..., ::-1].reshape(h, w * 3)
    pad = stride - rows.shape[1]
    if pad:
        rows = np.concatenate([rows, np.zeros((h, pad), dtype=np.uint8)], axis=1)
    return np.ascontiguousarray(rows).tobytes()


_P = None


def P():
    """The protocol constants module (refclient), imported on first use."""
    global _P
    if _P is None:
        from swcore.session import P as mod
        _P = mod
    return _P


def message_page(fonts, face_info, key, width, title, lines):
    """A page of plain text built by the server itself (load failures): a bold heading and
    lines wrapped to the viewport width, in the client's sans-serif face."""
    from swcore.session import Page
    objs, pfonts = [], {}
    y, margin = 16.0, 12.0
    for k, (text, size, bold) in enumerate([(title, 20, True)] + [(t, 14, False) for t in lines]):
        face = fonts.face("Liberation Sans", "700" if bold else "400", "normal")
        fid = client_face(face_info, "Sans", bold, False) if face else None
        if fid is None:
            continue
        ttf = face[3]
        key_f = (fid, fx(size), 0, 0)
        lid = next((i for i, v in pfonts.items() if v == key_f), None)
        if lid is None:
            lid = len(pfonts) + 1
            pfonts[lid] = key_f
        words, line = text.split(" "), ""
        rows = []
        for wd in words:
            cand = (line + " " + wd).strip()
            wpx = sum(ttf.advance(ord(c), size) or size / 2 for c in cand)
            if line and wpx > width - 2 * margin:
                rows.append(line)
                line = wd
            else:
                line = cand
        rows.append(line)
        for row in rows:
            data = row.encode("cp1252", "replace")
            advs = [fx(ttf.advance(ord(c), size) or size / 2) for c in row]
            if data:
                objs.append({"op": P().TEXT, "font_id": lid, "color": (0, 0, 0), "x": fx(margin),
                             "baseline": fx(y + ttf.ascent_px(size)), "flags": 0,
                             "char_count": len(data), "text": data, "advances": advs,
                             "clip": None, "header_flags": 0, "parent_id": 0})
            y += size * 1.4
        y += 8
    for i, o in enumerate(objs):
        o["object_id"], o["paint_order"] = i + 1, i
    return Page(key, title.encode("cp1252", "replace"), fx(width), fx(y + 16), WHITE, pfonts, {}, objs)
