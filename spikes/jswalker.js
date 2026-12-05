// Engine-agnostic DOM walker (milestone 0, option 3).
// Uses only standard web APIs: getComputedStyle, Element.getClientRects,
// Range.getClientRects. No Chromium-specific calls, so the same script
// should run under Firefox and WebKit as well.
//
// Output (all coordinates in document space, CSS px):
//   elements[]: {id, o (DOM/tree order), p (parent id), tag, rects[[x,y,w,h]...], s (style index),
//                clip [x,y,w,h]|null, href?, src?, nat?[w,h], bg?}
//   texts[]:    {o (tree order), p (parent element id), s (style index), clip, x, y, w, h,
//                t (text of one line fragment), adv[] (per-char advance, px)}
//   styles[]:   interned arrays of PROPS values
//   pseudo:     count of ::before/::after with content (the walker cannot
//               get their geometry: known blind spot)
() => {
  const t0 = performance.now();
  const PROPS = [
    'display', 'visibility', 'position', 'z-index', 'opacity', 'transform',
    'filter', 'box-shadow', 'overflow-x', 'overflow-y',
    'color', 'background-color', 'background-image',
    'border-top-width', 'border-right-width', 'border-bottom-width', 'border-left-width',
    'border-top-style', 'border-right-style', 'border-bottom-style', 'border-left-style',
    'border-top-color', 'border-right-color', 'border-bottom-color', 'border-left-color',
    'font-family', 'font-size', 'font-weight', 'font-style', 'text-decoration-line',
    'text-transform', 'clip-path'
  ];
  const SKIP_CHILDREN = new Set(['svg', 'canvas', 'video', 'iframe', 'img', 'object',
    'embed', 'select', 'textarea', 'script', 'style', 'noscript', 'template', 'head']);
  const sx = window.scrollX, sy = window.scrollY;
  const r2 = v => Math.round(v * 100) / 100;
  const rr = r => [r2(r.left + sx), r2(r.top + sy), r2(r.width), r2(r.height)];

  const styles = [], styleIdx = new Map();
  function internStyle(cs) {
    const vals = PROPS.map(p => cs.getPropertyValue(p));
    const key = vals.join('\u0001');
    let i = styleIdx.get(key);
    if (i === undefined) { i = styles.length; styles.push(vals); styleIdx.set(key, i); }
    return i;
  }
  function intersect(a, b) {
    if (!a) return b; if (!b) return a;
    const x = Math.max(a[0], b[0]), y = Math.max(a[1], b[1]);
    const x2 = Math.min(a[0] + a[2], b[0] + b[2]), y2 = Math.min(a[1] + a[3], b[1] + b[3]);
    return [r2(x), r2(y), r2(Math.max(0, x2 - x)), r2(Math.max(0, y2 - y))];
  }

  const elements = [], texts = [];
  let pseudo = 0, nextId = 0, charsMeasured = 0, seq = 0;
  const range = document.createRange();

  function visitText(node, parentId, sIdx, clip) {
    const data = node.data;
    if (!data) return;
    let run = null;
    const flush = () => { if (run && run.t.trim()) texts.push(run); run = null; };
    for (let i = 0; i < data.length; ) {
      const cp = data.codePointAt(i);
      const n = cp > 0xffff ? 2 : 1;
      range.setStart(node, i); range.setEnd(node, i + n);
      const rs = range.getClientRects();
      charsMeasured++;
      let r = null;
      for (let k = 0; k < rs.length; k++) if (rs[k].width > 0) { r = rs[k]; break; }
      const ch = data.substr(i, n);
      i += n;
      if (!r) continue;                      // collapsed whitespace / not rendered
      const x = r.left + sx, y = r.top + sy;
      if (run && (Math.abs(y - run.y) > 1 || x < run.x + run.w - 1)) flush();  // line wrap
      if (!run) run = {o: seq++, p: parentId, s: sIdx, clip, x: r2(x), y: r2(y), w: 0, h: r2(r.height), t: '', adv: []};
      run.t += /\s/.test(ch) ? ' ' : ch;
      run.adv.push(r2(r.width));
      run.w = r2(x + r.width - run.x);
      if (r.height > run.h) run.h = r2(r.height);
    }
    flush();
  }

  function childrenOf(el) {
    if (el.shadowRoot) return el.shadowRoot.childNodes;
    if (el.tagName === 'SLOT') {
      const a = el.assignedNodes({flatten: true});
      return a.length ? a : el.childNodes;
    }
    return el.childNodes;
  }

  function visitEl(el, parentId, clip) {
    const cs = getComputedStyle(el);
    if (cs.display === 'none') return;
    for (const ps of ['::before', '::after']) {
      const c = getComputedStyle(el, ps).content;
      if (c && c !== 'none' && c !== 'normal') pseudo++;
    }
    const id = nextId++;
    const tag = el.tagName.toLowerCase();
    const sIdx = internStyle(cs);
    const rec = {id, o: seq++, p: parentId, tag, rects: Array.from(el.getClientRects()).filter(r => r.width || r.height).map(rr), s: sIdx, clip};
    if (tag === 'a' && el.href) rec.href = el.href;
    if (tag === 'img') { rec.src = el.currentSrc || el.src; rec.nat = [el.naturalWidth, el.naturalHeight]; }
    const bg = cs.backgroundImage;
    if (bg && bg !== 'none') rec.bg = bg.length > 300 ? bg.slice(0, 300) + '…' : bg;
    elements.push(rec);
    if (SKIP_CHILDREN.has(tag)) return;

    let childClip = clip;
    if ((cs.overflowX !== 'visible' || cs.overflowY !== 'visible') && rec.rects.length) {
      const b = el.getBoundingClientRect();
      const bl = parseFloat(cs.borderLeftWidth) || 0, bt = parseFloat(cs.borderTopWidth) || 0;
      const pad = [b.left + sx + bl, b.top + sy + bt, el.clientWidth, el.clientHeight];
      childClip = intersect(clip, pad.map(r2));
    }
    // position:fixed escapes ancestor overflow clips (except transformed ones; ignored here)
    if (cs.position === 'fixed') childClip = null;

    for (const n of childrenOf(el)) {
      if (n.nodeType === 1) visitEl(n, id, childClip);
      else if (n.nodeType === 3 && cs.visibility === 'visible') visitText(n, id, sIdx, childClip);
    }
  }

  visitEl(document.documentElement, -1, null);
  const de = document.documentElement;
  return {
    url: location.href, title: document.title,
    docW: Math.max(de.scrollWidth, document.body ? document.body.scrollWidth : 0),
    docH: Math.max(de.scrollHeight, document.body ? document.body.scrollHeight : 0),
    viewport: [window.innerWidth, window.innerHeight],
    props: PROPS, styles, elements, texts, pseudo, charsMeasured,
    inPageMs: Math.round(performance.now() - t0)
  };
}
