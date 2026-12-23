"""Milestone 2 text validation: capture.

For each reference site, at an 800x600 viewport:
  1. load the page with the regular Chrome UA (D-007);
  2. map every element's font family to a Liberation family (Sans, Serif or Mono, by the
     first family in its computed font-family; icon fonts are left alone) and disable
     kerning and ligatures, as the server will (D-008);
  3. measure every rendered character with Range.getClientRects (the JS walker, ground
     truth), keeping full precision;
  4. ask Chromium which platform fonts rendered each element's text
     (CSS.getPlatformFontsForNode);
  5. capture DOMSnapshot text boxes with the font properties (the server's own source).

Output: spikes/out/m2/<slug>.json (git-ignored). Analysis: textval_analyze.py.
Usage: .venv/bin/python spikes/m2/textval_capture.py [slug ...]
"""
import json
import sys
import time
from pathlib import Path

from playwright.sync_api import sync_playwright

HERE = Path(__file__).resolve().parent
OUT = HERE.parent / "out" / "m2"
SITES = {
    "wikipedia": "https://en.wikipedia.org/wiki/Intel_80486",
    "hn": "https://news.ycombinator.com",
    "github": "https://github.com/torvalds/linux",
    "g1": "https://g1.globo.com",
    "discourse": "https://meta.discourse.org",
}
SNAP_PROPS = ["font-family", "font-size", "font-weight", "font-style", "letter-spacing",
              "word-spacing", "text-transform", "font-variant-caps", "text-align"]

# Maps families to Liberation and disables kerning and ligatures. Returns counts.
MAP_FONTS_JS = r"""() => {
  const st = document.createElement('style');
  st.textContent = '*, *::before, *::after { font-kerning: none !important; ' +
    'font-variant-ligatures: none !important; font-feature-settings: "kern" 0, "liga" 0 !important; }';
  document.head.appendChild(st);
  const ICON = /icon|awesome|material|glyph|symbol|octicon|emoji|fontello|dashicons/i;
  const MONO = /mono|courier|consolas|menlo|monaco|code|lucida console|ui-monospace|sfmono/i;
  const SERIF = /^(times|georgia|garamond|palatino|cambria|charter|book antiqua|ui-serif)|serif/i;
  const counts = {sans: 0, serif: 0, mono: 0, icon: 0};
  for (const el of document.querySelectorAll('*')) {
    const fam = getComputedStyle(el).fontFamily;
    const first = fam.split(',')[0].trim().replace(/^["']|["']$/g, '');
    let to;
    if (ICON.test(first)) { counts.icon++; continue; }
    if (MONO.test(first)) { to = 'Liberation Mono'; counts.mono++; }
    else if (SERIF.test(first) && !/sans/i.test(first)) { to = 'Liberation Serif'; counts.serif++; }
    else { to = 'Liberation Sans'; counts.sans++; }
    el.style.setProperty('font-family', '"' + to + '"', 'important');
  }
  return counts;
}"""

# Ground truth: every rendered character, full precision, grouped in line fragments.
WALK_JS = r"""() => {
  const t0 = performance.now();
  const SKIP = new Set(['svg', 'canvas', 'video', 'iframe', 'img', 'object', 'embed', 'select',
                        'textarea', 'script', 'style', 'noscript', 'template', 'head']);
  const sx = window.scrollX, sy = window.scrollY;
  const range = document.createRange();
  const els = [], runs = [];
  window.__swEls = [];
  let chars = 0;
  function rec(el, cs, blk, tx) {
    const i = els.length;
    window.__swEls.push(el);
    els.push({tag: el.tagName.toLowerCase(), fam: cs.fontFamily, sz: parseFloat(cs.fontSize),
              wt: cs.fontWeight, st: cs.fontStyle, ls: cs.letterSpacing, wsp: cs.wordSpacing,
              al: cs.textAlign, tt: cs.textTransform, fv: cs.fontVariantCaps, ws: cs.whiteSpace,
              dir: cs.direction, wm: cs.writingMode, blk, tx});
    return i;
  }
  function visitText(node, ei) {
    const data = node.data;
    let run = null;
    const flush = () => { if (run && run.t.trim()) runs.push(run); run = null; };
    for (let i = 0; i < data.length; ) {
      const cp = data.codePointAt(i), n = cp > 0xffff ? 2 : 1;
      range.setStart(node, i); range.setEnd(node, i + n);
      const rs = range.getClientRects();
      let r = null;
      for (let k = 0; k < rs.length; k++) if (rs[k].width > 0) { r = rs[k]; break; }
      const ch = data.substr(i, n);
      i += n;
      chars++;
      if (!r) continue;
      const x = r.left + sx, y = r.top + sy;
      if (run && (Math.abs(y - run.y) > 1 || x < run.xs[run.xs.length - 1])) flush();
      if (!run) run = {e: ei, y, h: r.height, t: '', xs: [], ws: []};
      run.t += /\s/.test(ch) ? ' ' : ch;
      run.xs.push(x); run.ws.push(r.width);
    }
    flush();
  }
  function kids(el) {
    if (el.shadowRoot) return el.shadowRoot.childNodes;
    if (el.tagName === 'SLOT') { const a = el.assignedNodes({flatten: true}); return a.length ? a : el.childNodes; }
    return el.childNodes;
  }
  function visit(el, blk, tx) {
    const cs = getComputedStyle(el);
    if (cs.display === 'none') return;
    const tag = el.tagName.toLowerCase();
    // Only transforms that scale, rotate or skew change glyph advances; translations do not.
    const m = cs.transform.match(/^matrix(3d)?\((.*)\)$/);
    let scales = false;
    if (m) {
      const v = m[2].split(',').map(Number);
      scales = m[1] ? !(v[0] === 1 && v[1] === 0 && v[4] === 0 && v[5] === 1)
                    : !(v[0] === 1 && v[1] === 0 && v[2] === 0 && v[3] === 1);
    }
    const myTx = tx || scales || (cs.scale && cs.scale !== 'none') || (cs.rotate && cs.rotate !== 'none') ||
                 (cs.zoom && cs.zoom !== '1');
    let ei = -1;
    const isInline = cs.display === 'inline' || cs.display === 'contents';
    let blockId = blk;
    if (!isInline) { ei = rec(el, cs, null, myTx); els[ei].blk = ei; blockId = ei; }
    if (SKIP.has(tag)) return;
    for (const n of kids(el)) {
      if (n.nodeType === 1) visit(n, blockId, myTx);
      else if (n.nodeType === 3 && cs.visibility === 'visible' && n.data.trim()) {
        if (ei < 0) ei = rec(el, cs, blockId, myTx);
        visitText(n, ei);
      }
    }
  }
  visit(document.documentElement, null, false);
  return JSON.stringify({els, runs, chars, ms: Math.round(performance.now() - t0)});
}"""


def capture(p, slug, url):
    browser = p.chromium.launch()
    probe = browser.new_page()
    ua = probe.evaluate("navigator.userAgent").replace("HeadlessChrome/", "Chrome/")
    probe.close()
    page = browser.new_page(viewport={"width": 800, "height": 600}, user_agent=ua)
    cdp = page.context.new_cdp_session(page)
    meta = {"slug": slug, "url": url, "chromium": browser.version}
    try:
        page.goto(url, wait_until="load", timeout=60000)
    except Exception as ex:
        meta["goto_error"] = str(ex)[:200]
    try:
        page.wait_for_load_state("networkidle", timeout=10000)
    except Exception:
        pass
    page.wait_for_timeout(1500)
    meta["mapped"] = page.evaluate(MAP_FONTS_JS)
    page.evaluate("document.fonts.ready.then(() => 0)")
    page.wait_for_timeout(500)

    t = time.perf_counter()
    walk = json.loads(page.evaluate(WALK_JS))
    meta["walk_ms"] = round((time.perf_counter() - t) * 1000)

    # platform fonts actually used for each element's text
    cdp.send("DOM.enable")
    cdp.send("CSS.enable")
    cdp.send("DOM.getDocument", {"depth": -1, "pierce": True})
    t = time.perf_counter()
    used = sorted({r["e"] for r in walk["runs"]})
    fonts = {}
    for ei in used:
        try:
            obj = cdp.send("Runtime.evaluate", {"expression": f"window.__swEls[{ei}]"})["result"]["objectId"]
            nid = cdp.send("DOM.requestNode", {"objectId": obj})["nodeId"]
            fonts[ei] = cdp.send("CSS.getPlatformFontsForNode", {"nodeId": nid})["fonts"]
        except Exception as ex:
            fonts[ei] = {"error": str(ex)[:120]}
    meta["fonts_ms"] = round((time.perf_counter() - t) * 1000)

    t = time.perf_counter()
    snap = cdp.send("DOMSnapshot.captureSnapshot", {"computedStyles": SNAP_PROPS})
    meta["snapshot_ms"] = round((time.perf_counter() - t) * 1000)
    strings = snap["strings"]
    boxes = []
    for d in snap["documents"]:
        lay, tb = d["layout"], d["textBoxes"]
        for k, li in enumerate(tb["layoutIndex"]):
            ti = lay["text"][li]
            if ti < 0:
                continue
            s, n = tb["start"][k], tb["length"][k]
            st = [strings[x] if x >= 0 else "" for x in lay["styles"][li]]
            boxes.append({"b": tb["bounds"][k], "t": strings[ti][s:s + n], "st": st})
    browser.close()
    return {"meta": meta, "props": SNAP_PROPS, "els": walk["els"], "runs": walk["runs"],
            "chars": walk["chars"], "fonts": fonts, "boxes": boxes}


def main():
    sys.exit("disabled: this experiment opened websites with Playwright's pinned browser, which now opens "
             "local test pages only (D-235)")
    OUT.mkdir(parents=True, exist_ok=True)
    with sync_playwright() as p:
        for slug in sys.argv[1:] or list(SITES):
            try:
                data = capture(p, slug, SITES[slug])
            except Exception as ex:
                print(f"{slug}: FAILED {ex}", file=sys.stderr)
                continue
            (OUT / f"{slug}.json").write_text(json.dumps(data, ensure_ascii=False))
            m = data["meta"]
            print(slug, m.get("mapped"), "runs", len(data["runs"]), "boxes", len(data["boxes"]),
                  "walk_ms", m["walk_ms"], "fonts_ms", m["fonts_ms"], m.get("goto_error", ""))


if __name__ == "__main__":
    main()
