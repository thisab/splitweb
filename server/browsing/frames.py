"""Clicks inside frames (D-214, PROTOCOL.md 9.5.1 and 10.12 step 4 item 4.4,
docs/d/H-FRAME-INTERACTION.md).

At a capture with --frames show and INTERACTION, every frame element of the main document
that is shown as it is (no transparency, filter, mask, clip path, blend mode, transform other
than a translation, zoom or perspective, on it or any ancestor) has its document read in an
isolated world of that frame: the LINK, BUTTON and CHECKBOX elements (D-195 rules, with the
ARIA selection roles of D-215 (browsing/roles.py); no text fields), their boxes, the frame elements inside it (to DEPTH_MAX levels), and its visible-state
digest. A same-process frame is reached through the session of its parent; a frame in another
process through a CDP session of its own (Playwright's new_cdp_session(frame)), kept for the
page load (FrameSessions). The converter turns them into regions after the frame's pixels are
taken, and only if the digest did not change meanwhile (FrameScan.redigest).

At a click on such a region, interact.Interaction.run_frame checks the whole chain: every frame
element and its frame's load, the digests, the target, then the hit tests innermost first and
the main document last, then dispatches at the main viewport point.

Nothing here logs text, URLs or values: counts, reasons, sizes and, in the diagnostic of the
elements left out (report()), tag, role, cursor and ARIA-state tokens and boxes only."""
import re
import time

from .roles import ROLES_JS
from .world import World

DEPTH_MAX = 3                 # frame levels below the main document
FRAME_DOCS_MAX = 24           # frame documents read per capture
FRAME_REGIONS_MAX = 128       # regions (elements) per frame document
SCAN_NODES_MAX = 4000         # elements walked per frame document (regions and digest); more: no regions
SCAN_BUDGET_S = 1.5           # reading all the frames of one capture, at most
SESSIONS_MAX = 32             # CDP sessions of frames in other processes, per page load
DIAG_MAX = 8                  # elements described per frame document in the diagnostic (log only)
DIAG_DOCS_MAX = 8             # frame documents with a diagnostic line, per capture
# what the scan says of an element that looks like a control and has no region (the diagnostic)
LEFT_REASONS = frozenset(("no kind", "pointer-events", "inert", "inside a control", "inside a link", "disabled",
                          "not http", "aria-disabled", "not outermost", "hidden", "clipped", "no box", "covered",
                          "over the item cap"))
GROUP = "splitweb-frames"

# Helpers shared by the scan and the checks (function declarations, inlined into each script).
LIB = ROLES_JS + r"""
  const HTMLNS = 'http://www.w3.org/1999/xhtml';
  const FH = ['iframe', 'frame', 'object', 'embed'];
  const R = Math.round;
  function upC(n) { return n.nodeType === 11 ? n.host : (n.parentNode || null); }
  function isOwner(e) { return e && e.namespaceURI === HTMLNS && (e.localName === 'iframe' || e.localName === 'frame'); }
  function isHost(e) { return e && e.namespaceURI === HTMLNS && FH.includes(e.localName); }
  // the element and every ancestor in this document: '' when nothing alters how the frame is seen
  function effects(el) {
    for (let n = el; n && n.nodeType === 1; n = upC(n)) {
      const c = getComputedStyle(n);
      if (parseFloat(c.opacity) < 1) return 'opacity';
      if (c.filter !== 'none' || (c.backdropFilter && c.backdropFilter !== 'none')) return 'filter';
      if ((c.maskImage && c.maskImage !== 'none') || (c.webkitMaskImage && c.webkitMaskImage !== 'none')) return 'mask';
      if (c.clipPath && c.clipPath !== 'none') return 'clip-path';
      if (c.mixBlendMode && c.mixBlendMode !== 'normal') return 'blend';
      if (c.transform !== 'none' && !/^matrix\(1, 0, 0, 1, [-0-9.e]+, [-0-9.e]+\)$/.test(c.transform)) return 'transform';
      if ((c.scale && c.scale !== 'none') || (c.rotate && c.rotate !== 'none')) return 'transform';
      if ((c.perspective && c.perspective !== 'none') || (c.offsetPath && c.offsetPath !== 'none')) return 'perspective';
      if (c.zoom && c.zoom !== '1' && c.zoom !== 'normal') return 'zoom';
    }
    return '';
  }
  function contentBox(el) {
    const r = el.getBoundingClientRect(), c = getComputedStyle(el);
    const pl = parseFloat(c.paddingLeft) || 0, pt = parseFloat(c.paddingTop) || 0;
    const pr = parseFloat(c.paddingRight) || 0, pb = parseFloat(c.paddingBottom) || 0;
    return [r.left + el.clientLeft + pl, r.top + el.clientTop + pt,
            Math.max(0, el.clientWidth - pl - pr), Math.max(0, el.clientHeight - pt - pb)];
  }
  function borderBox(el) { const r = el.getBoundingClientRect(); return [r.left, r.top, r.width, r.height]; }
  function hitAt(x, y) {
    let h = document.elementFromPoint(x, y);
    while (h && h.shadowRoot) {
      const i = h.shadowRoot.elementFromPoint(x, y);
      if (!i || i === h) break;
      h = i;
    }
    return h;
  }
  function within(h, el) { for (let n = h; n; n = upC(n)) if (n === el) return true; return false; }
  // D-225: a label's region, checked on the label (el) and its control (ctl) as they are now:
  // the browser's label.control must still be ctl, of the region's kind, enabled and not inert
  function ctlKind(c) {
    if (!c || c.namespaceURI !== HTMLNS) return 0;
    if (c.localName === 'button') return 2;
    if (c.localName !== 'input') return 0;
    return (c.type === 'checkbox' || c.type === 'radio') ? 4 : ['submit', 'button', 'reset', 'image'].includes(c.type) ? 2 : 0;
  }
  function labelCheck(el, ctl, kind) {
    if (!(el.namespaceURI === HTMLNS && el.localName === 'label')) return {r: 'stale', why: 'not a label'};
    if (!ctl || !ctl.isConnected) return {r: 'stale', why: 'the label\'s control is gone'};
    if (el.control !== ctl) return {r: 'stale', why: 'the label\'s control changed'};
    if (ctlKind(ctl) !== kind) return {r: 'stale', why: 'the label\'s control is of another kind'};
    if (ctl.matches(':disabled')) return {r: 'refused', why: 'the label\'s control is disabled'};
    if (ctl.closest('[inert]') || el.closest('[inert]')) return {r: 'refused', why: 'the label or its control is inert'};
    return null;
  }
  // the interactive element between the hit element h and the label el (exclusive) that would take
  // the click instead of the label, other than its control: its tag, or ''
  function labelInner(h, el, ctl) {
    for (let n = h; n && n !== el; n = upC(n)) {
      if (n === ctl || n.nodeType !== 1) continue;
      const t = n.localName, ht = n.namespaceURI === HTMLNS;
      if (ht && (['button', 'select', 'textarea', 'summary', 'label', 'details'].includes(t) || FH.includes(t) ||
                 (t === 'input' && n.type !== 'hidden') || (t === 'a' && n.hasAttribute('href')))) return t;
      if (n.isContentEditable || roleKind(n)) return t;
    }
    return '';
  }
  // [kind, flags] of an element whose kind comes from its ARIA role (D-215): one without a kind
  // of its own (a link, a form control, a button, a summary or a frame host), or null
  function byRole(e) {
    const n = e.localName;
    if (e.namespaceURI === HTMLNS && (FH.includes(n) || ['input', 'textarea', 'select', 'button', 'summary'].includes(n) ||
                                       (n === 'a' && e.hasAttribute('href')))) return null;
    return roleKind(e);
  }
  // D-195 kinds without TEXT_INPUT (none inside frames, D-214): 1 LINK, 2 BUTTON, 4 CHECKBOX, 0 none
  function frameKind(e, cs) {
    const n = e.localName, h = e.namespaceURI === HTMLNS;
    if (h && FH.includes(n)) return 0;
    if (h && n === 'input') {
      const t = e.type;
      return (t === 'checkbox' || t === 'radio') ? 4 : ['submit', 'button', 'reset', 'image'].includes(t) ? 2 : 0;
    }
    if (h && (n === 'textarea' || n === 'select')) return 0;
    if (h && n === 'a' && e.hasAttribute('href')) return 1;
    if (h && (n === 'button' || n === 'summary')) return 2;
    const rk = roleKind(e);
    if (rk) return rk[0];
    return cs.cursor === 'pointer' ? 2 : 0;
  }
  function walk(cb, max) {
    let n = 0;
    const st = [document];
    while (st.length) {
      const root = st.pop();
      for (const e of root.querySelectorAll('*')) {
        if (++n > max) return false;
        cb(e);
        if (e.shadowRoot) st.push(e.shadowRoot);
      }
    }
    return true;
  }
  let T = null;
  function table() {
    if (T) return T;
    T = [];
    for (let n = 0; n < 256; n++) {
      let c = n;
      for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
      T[n] = c >>> 0;
    }
    return T;
  }
  // the visible state of this document (10.12 step 4 item 4.4.4): what it shows in its viewport
  function digest(max) {
    const t = table();
    let c = 0xFFFFFFFF;
    const add = (v) => {
      const s = String(v);
      for (let i = 0; i < s.length; i++) {
        const u = s.charCodeAt(i);
        c = t[(c ^ u) & 0xFF] ^ (c >>> 8);
        c = t[(c ^ (u >>> 8)) & 0xFF] ^ (c >>> 8);
      }
      c = t[(c ^ 0x1F) & 0xFF] ^ (c >>> 8);
    };
    const W = innerWidth, H = innerHeight;
    add(W); add(H); add(R(scrollX)); add(R(scrollY));
    let count = 0;
    const all = walk((e) => {
      count++;
      const r = e.getBoundingClientRect();
      if ((r.width <= 0 && r.height <= 0) || r.right <= 0 || r.bottom <= 0 || r.left >= W || r.top >= H) return;
      const cs = getComputedStyle(e);
      add(e.localName); add(R(r.left)); add(R(r.top)); add(R(r.width)); add(R(r.height));
      add(cs.visibility); add(cs.opacity);
      for (const k of e.childNodes) if (k.nodeType === 3) { const d = k.data.trim(); if (d) add(d.slice(0, 256)); }
      if (e.scrollLeft || e.scrollTop) { add(R(e.scrollLeft)); add(R(e.scrollTop)); }
      if (e.localName === 'img') add(e.currentSrc);
      if (e.localName === 'a') add(e.href);
      if (e.localName === 'input') { add(e.type); add(e.checked ? 1 : 0); }
      if (e.disabled) add('disabled');
      const ac = e.getAttribute('aria-checked'), ap = e.getAttribute('aria-pressed');
      if (ac !== null) add('c' + ac);
      if (ap !== null) add('p' + ap);
    }, max);
    return [all ? count : -1, (c ^ 0xFFFFFFFF) >>> 0];
  }
"""

# The scan of one document. a: {mode: "owners" (the main document: its frame elements only),
# "full" (a frame's document), "digest"; max_nodes, max_items}. The elements found are kept in
# the world (globalThis.__swScan) for World.nodes(); the page cannot see them.
SCAN_JS = r"""(a) => {""" + LIB + r"""
  if (a.mode === 'digest') return {digest: digest(a.max_nodes)};
  const els = [], items = [], owners = [];
  const W = innerWidth, H = innerHeight;
  function hiddenUp(e) {
    for (let n = e; n && n.nodeType === 1; n = upC(n)) if (parseFloat(getComputedStyle(n).opacity) === 0) return true;
    return false;
  }
  function clipOf(e) {
    let x0 = 0, y0 = 0, x1 = W, y1 = H;
    for (let p = upC(e); p && p.nodeType === 1; p = upC(p)) {
      if (p === document.documentElement || p === document.body) continue;    // they clip the viewport
      const c = getComputedStyle(p), d = c.display;
      if (c.overflowX === 'visible' && c.overflowY === 'visible') continue;
      // overflow applies to block, flex and grid containers only: an inline box, display: contents,
      // or a table part other than a cell or caption clips nothing, whatever its computed overflow
      if (d === 'inline' || d === 'contents' || d.startsWith('ruby') ||
          (d.startsWith('table-') && d !== 'table-cell' && d !== 'table-caption')) continue;
      const r = p.getBoundingClientRect();
      x0 = Math.max(x0, r.left + p.clientLeft); y0 = Math.max(y0, r.top + p.clientTop);
      x1 = Math.min(x1, r.left + p.clientLeft + p.clientWidth); y1 = Math.min(y1, r.top + p.clientTop + p.clientHeight);
      if (x1 <= x0 || y1 <= y0) return null;
    }
    return [x0, y0, x1, y1];
  }
  // D-225: a label of a checkbox, radio button or button (the browser's label.control): [kind,
  // flags, control] or [0, why]; counters only (lab), never names, values or addresses
  const lab = {labels: 0, with_regions: 0, kinds: {}, excluded: {}, invisible_controls: {}, invisible_labelled: {}};
  const inc = (d, k) => { d[k] = (d[k] || 0) + 1; };
  function clickControl(c) {
    if (c.namespaceURI !== HTMLNS) return false;
    if (c.localName === 'button') return true;
    return c.localName === 'input' && ['checkbox', 'radio', 'submit', 'button', 'reset', 'image'].includes(c.type);
  }
  function invisibleWhy(c) {
    if (c.getClientRects().length === 0) return 'no box';
    if (getComputedStyle(c).visibility !== 'visible') return 'hidden';
    if (hiddenUp(c)) return 'opacity 0';
    const r = c.getBoundingClientRect();
    return r.width * r.height <= 4 ? 'tiny' : '';
  }
  function labelKind(e) {
    lab.labels++;
    const c = e.control;
    if (!c) return [0, 'no control'];
    if (!clickControl(c)) return [0, 'other control'];
    if (c.matches(':disabled')) return [0, 'disabled control'];
    if (c.closest('[inert]')) return [0, 'control not eligible'];
    for (let p = upC(c); p && p.nodeType === 1; p = upC(p))
      if (['input', 'textarea', 'select', 'button'].includes(p.localName) || (p.localName === 'a' && p.hasAttribute('href')))
        return [0, 'control not eligible'];
    const inForm = c.hasAttribute('form') || !!c.closest('form');
    let kf;
    if (c.localName === 'input' && (c.type === 'checkbox' || c.type === 'radio'))
      kf = [4, (c.checked ? 1 : 0) | (c.type === 'radio' ? 2 : 0)];
    else if (c.localName === 'input') kf = [2, (c.type === 'submit' || c.type === 'image') && inForm ? 1 : 0];
    else {
      const t = (c.getAttribute('type') || 'submit').trim().toLowerCase();
      kf = [2, t !== 'button' && t !== 'reset' && inForm ? 1 : 0];
    }
    return [kf[0], kf[1], c];
  }
  // [kind, flags, why it has none, the label's control]
  function scanKind(e, cs) {
    if (e.namespaceURI === HTMLNS && e.localName === 'label' && cs.pointerEvents !== 'none' && !e.closest('[inert]')) {
      let inside = false;
      for (let p = upC(e); p && p.nodeType === 1; p = upC(p))
        if (['input', 'textarea', 'select', 'button'].includes(p.localName) || (p.localName === 'a' && p.hasAttribute('href')))
          inside = true;
      if (!inside) {
        const lk = labelKind(e);
        if (lk[0]) return [lk[0], lk[1], '', lk[2]];
        inc(lab.excluded, lk[1]);
        if (lk[1] === 'disabled control') return [0, 0, 'disabled'];
      }
    }
    const k = frameKind(e, cs);
    if (!k) return [0, 0, 'no kind'];
    if (cs.pointerEvents === 'none') return [0, 0, 'pointer-events'];
    if (e.closest('[inert]')) return [0, 0, 'inert'];
    for (let p = upC(e); p && p.nodeType === 1; p = upC(p)) {
      const pn = p.localName;
      if (['input', 'textarea', 'select', 'button'].includes(pn)) return [0, 0, 'inside a control'];
      if (pn === 'a' && p.hasAttribute('href')) return [0, 0, 'inside a link'];
      if (p.hasAttribute('inert')) return [0, 0, 'inert'];
    }
    if (e.matches(':disabled')) return [0, 0, 'disabled'];
    const n = e.localName;
    if (k === 1) return /^https?:$/.test(e.protocol || '') ? [1, 0, ''] : [0, 0, 'not http'];
    const rk = byRole(e);
    if (rk) return ariaTrue(e, 'aria-disabled') ? [0, 0, 'aria-disabled'] : [rk[0], rk[1], ''];
    if (k === 4) return [4, (e.checked ? 1 : 0) | (e.type === 'radio' ? 2 : 0), ''];
    const inForm = e.hasAttribute('form') || !!e.closest('form');
    if (n === 'input') return [2, (e.type === 'submit' || e.type === 'image') && inForm ? 1 : 0, ''];
    if (n === 'button') {
      const t = (e.getAttribute('type') || 'submit').trim().toLowerCase();
      return [2, t !== 'button' && t !== 'reset' && inForm ? 1 : 0, ''];
    }
    if (ariaTrue(e, 'aria-disabled')) return [0, 0, 'aria-disabled'];
    if (n === 'summary') return [2, 0, ''];
    const p = upC(e);
    if (p && p.nodeType === 1 && getComputedStyle(p).cursor === 'pointer') return [0, 0, 'not outermost'];   // the outermost one only
    return [2, 0, ''];
  }
  // the diagnostic (log only, D-215): the elements that look like controls (a role, a tabindex,
  // cursor: pointer, a link or a form control) left out, counted by reason, and the first
  // DIAG_MAX of them described by tag, role, cursor, ARIA state, tabindex and box: never their
  // text, values or addresses; every string a bounded token
  const left = {}, prio = [], rest = [];
  const tok = (s, n) => (typeof s === 'string' && s.length <= n && /^[a-z][a-z0-9-]*$/.test(s)) ? s : '?';
  function lookLike(e, cs) {
    return e.hasAttribute('role') || e.hasAttribute('tabindex') || cs.cursor === 'pointer' ||
           (e.namespaceURI === HTMLNS && ['a', 'button', 'input', 'select', 'textarea', 'summary'].includes(e.localName));
  }
  function leave(e, cs, why) {
    if (!lookLike(e, cs)) return;
    left[why] = (left[why] || 0) + 1;
    const p = e.hasAttribute('role') || e.hasAttribute('tabindex');
    const to = p ? prio : rest;
    if (to.length >= a.diag_max) return;
    const ra = e.getAttribute('role'), ac = e.getAttribute('aria-checked');
    const r = e.getClientRects()[0];
    let acs = '';
    if (ac !== null) {
      const v = lowA(ac.replace(/^[ \t\n\f\r]+|[ \t\n\f\r]+$/g, ''));
      acs = ['true', 'false', 'mixed'].includes(v) ? v : '?';
    }
    to.push({t: tok(e.localName, 24), r: ra === null ? '' : tok(lowA(ra.trim()).split(/[ \t\n\f\r]+/)[0], 24),
             c: tok(cs.cursor, 16), ac: acs, ad: ariaTrue(e, 'aria-disabled') ? 1 : 0,
             ti: e.hasAttribute('tabindex') ? Math.max(-1, Math.min(999, e.tabIndex | 0)) : null,
             b: r ? [R(r.left), R(r.top), R(r.width), R(r.height)] : null, why});
  }
  const all = walk((e) => {
    if (isOwner(e)) {
      const cs = getComputedStyle(e);
      if (e.getClientRects().length && cs.visibility === 'visible') {
        owners.push({i: els.length, box: contentBox(e), border: borderBox(e), eff: effects(e)});
        els.push(e);
      }
      return;
    }
    if (a.mode !== 'full') return;
    const cs = getComputedStyle(e);
    if (items.length >= a.max_items) return leave(e, cs, 'over the item cap');
    const kf = scanKind(e, cs);
    if (!kf[0]) return leave(e, cs, kf[2]);
    if (cs.visibility !== 'visible' || hiddenUp(e)) {
      if (clickControl(e)) inc(lab.invisible_controls, cs.visibility !== 'visible' ? 'hidden' : 'opacity 0');
      return leave(e, cs, 'hidden');
    }
    const cl = clipOf(e);
    if (!cl) return leave(e, cs, 'clipped');
    const rects = [];
    for (const r of e.getClientRects()) {
      const x0 = Math.max(r.left, cl[0]), y0 = Math.max(r.top, cl[1]), x1 = Math.min(r.right, cl[2]), y1 = Math.min(r.bottom, cl[3]);
      if (x1 > x0 && y1 > y0) rects.push([x0, y0, x1 - x0, y1 - y0]);
    }
    if (!rects.length) return leave(e, cs, e.getClientRects().length ? 'clipped' : 'no box');
    const bb = e.getBoundingClientRect();
    if (clickControl(e) && bb.width * bb.height <= 4) inc(lab.invisible_controls, 'tiny');      // log only
    // the frame's own hit test at the centre of its first part: covered there, it is left out
    const q = rects[0];
    if (!within(hitAt(q[0] + q[2] / 2, q[1] + q[3] / 2), e)) return leave(e, cs, 'covered');
    const it = {i: els.length, k: kf[0], f: kf[1], href: kf[0] === 1 ? e.href : '', rects};
    items.push(it);
    els.push(e);
    if (kf[3]) {
      it.c = els.length;
      els.push(kf[3]);
      lab.with_regions++;
      inc(lab.kinds, kf[0] === 4 ? (kf[1] & 2 ? 'radio' : 'checkbox') : 'button');
      const iw = invisibleWhy(kf[3]);
      if (iw) inc(lab.invisible_labelled, iw);
    }
  }, a.mode === 'full' ? a.max_nodes : 1e9);
  globalThis.__swScan = els;
  const out = {owners, sx: scrollX, sy: scrollY, w: W, h: H};
  if (a.mode === 'full') {
    out.items = items;
    out.over = !all;
    out.digest = digest(a.max_nodes);
    out.left = left;
    out.cand = prio.concat(rest).slice(0, a.diag_max);
    out.labels = lab;
  }
  return out;
}"""

# 10.12 step 4 item 4.4 in a frame's document, on the element of this level: the next frame
# element of the chain (role "owner", its content box `box` in this document's viewport) or the
# target (role "target", its kind). phase "state": the checks and this document's digest;
# phase "hit": the hit test at (px, py) of this document's viewport.
FRAME_CHECK_JS = r"""function (el, a, ctl) {""" + LIB + r"""
  const no = (r, why) => ({r, why});
  if (!el || !el.isConnected) return no('stale', 'the element is gone');
  const cs = getComputedStyle(el);
  if (el.getClientRects().length === 0 || cs.visibility !== 'visible') return no('stale', 'the element is not rendered');
  let cb = null;
  if (a.role === 'owner') {
    if (!isOwner(el)) return no('stale', 'not a frame element');
    const e = effects(el);
    if (e) return no('stale', 'the frame element is altered (' + e + ')');
    cb = contentBox(el);
    for (let i = 0; i < 4; i++) if (Math.abs(cb[i] - a.box[i]) > 1) return no('stale', 'the frame element moved or was resized');
  } else if (a.label) {
    const lr = labelCheck(el, ctl, a.kind);
    if (lr) return lr;
  } else {
    if (frameKind(el, cs) !== a.kind) return no('stale', 'the element is of another kind');
    if (el.matches(':disabled')) return no('refused', 'the element is disabled');
    if (a.kind === 4 && byRole(el) && ariaTrue(el, 'aria-disabled')) return no('refused', 'the element is disabled (aria-disabled)');
  }
  if (a.phase === 'state') return {r: 'ok', digest: digest(a.max_nodes), w: innerWidth, h: innerHeight, cb};
  if (!(a.px >= 0 && a.py >= 0 && a.px < innerWidth && a.py < innerHeight)) return no('stale', 'the point is outside the frame');
  const h = hitAt(a.px, a.py);
  if (a.role === 'owner') {
    if (h !== el) return no('stale', 'another element is at the point (' + (h ? h.localName : 'nothing') + ')');
    cb = contentBox(el);
    if (!(a.px >= cb[0] && a.py >= cb[1] && a.px < cb[0] + cb[2] && a.py < cb[1] + cb[3])) return no('stale', 'the point is not inside the frame');
    return {r: 'ok'};
  }
  if (h && h !== el && isHost(h)) return no('stale', 'a frame is at the point (' + h.localName + ')');
  if (!within(h, el)) return no('stale', 'another element is at the point (' + (h ? h.localName : 'nothing') + ')');
  if (a.label) {
    const t = labelInner(h, el, ctl);
    if (t) return no('stale', 'an interactive element inside the label is at the point (' + t + ')');
  }
  return {r: 'ok'};
}"""


def frame_loader(cdp, frame_id):
    """The loaderId of frame frame_id if it is a frame of this session's process, else None."""
    st = [cdp.send("Page.getFrameTree")["frameTree"]]
    while st:
        t = st.pop()
        f = t["frame"]
        if f["id"] == frame_id:
            return f.get("loaderId") or "?"
        st.extend(t.get("childFrames", ()))
    return None


class FrameSessions:
    """The CDP sessions of frames in other processes, for one page load: by the id of their
    frame (the root of their frame tree). Detached at the next page load."""

    def __init__(self):
        self.load, self.by_frame, self.sessions, self.tried = None, {}, [], set()

    def page_load(self, key):
        if key != self.load:
            self.close()
            self.load = key

    def close(self):
        for s in self.sessions:
            try:
                s.detach()
            except Exception:
                pass
        self.by_frame, self.sessions, self.tried = {}, [], set()

    def session_for(self, page, parent, frame_id):
        """The session that holds frame frame_id: its parent's, if the frame is in the parent's
        process, else a session of its own; None if there is none (the frame went away)."""
        if frame_loader(parent, frame_id) is not None:
            return parent
        s = self.by_frame.get(frame_id)
        if s is not None:
            try:
                if frame_loader(s, frame_id) is not None:
                    return s
            except Exception:
                pass
            del self.by_frame[frame_id]
        main = page.main_frame
        for f in page.frames:
            if f == main:
                continue
            k = (id(f), f.url)
            if k in self.tried:
                continue
            if len(self.sessions) >= SESSIONS_MAX:
                break
            self.tried.add(k)
            try:
                s = page.context.new_cdp_session(f)
            except Exception:
                continue            # a frame of its parent's process: no session of its own
            try:
                root = s.send("Page.getFrameTree")["frameTree"]["frame"]["id"]
            except Exception:
                try:
                    s.detach()
                except Exception:
                    pass
                continue
            self.sessions.append(s)
            self.by_frame[root] = s
        return self.by_frame.get(frame_id)


class Owner:
    """A frame element: bid (in its document), box (content box) and border (border box), in
    page px for the main document and in its document's viewport px below; eff: '' or what
    alters it; frame_id; doc (FrameDoc) once read, or why it was not."""
    __slots__ = ("bid", "box", "border", "eff", "frame_id", "doc", "why")

    def __init__(self, bid, frame_id, box, border, eff):
        self.bid, self.frame_id, self.box, self.border, self.eff = bid, frame_id, box, border, eff
        self.doc, self.why = None, ""


class FrameDoc:
    """A frame's document as read: its frame and load, viewport size and scroll, digest,
    whether it was too large to read whole (over), its items [(kind, flags, href, rects in its
    viewport px, bid, the bid of a label's control or None)], its frame elements [Owner] and its
    label counters (D-225)."""
    __slots__ = ("frame_id", "loader", "size", "scroll", "digest", "over", "items", "owners", "world", "depth",
                 "left", "cand", "labels")

    def __init__(self, frame_id, loader, world, depth=1):
        self.frame_id, self.loader, self.world, self.depth = frame_id, loader, world, depth
        self.size, self.scroll, self.digest, self.over, self.items, self.owners = (0, 0), (0, 0), None, False, [], []
        self.left, self.cand, self.labels = {}, [], {}


class FrameScan:
    """The frames of one capture: owners (the main document's frame elements) and the documents
    read, with what stopped the others (stats)."""

    def __init__(self):
        self.owners, self.docs, self.stats = [], [], {}

    def count(self, why):
        self.stats[why] = self.stats.get(why, 0) + 1

    def redigest(self):
        """The frame ids whose visible state changed since they were read, or could not be read
        again (after the frame's pixels were taken: 9.5.1 Coherence)."""
        changed = set()
        for fd in self.docs:
            d = read_digest(fd)
            if d is None or d != fd.digest:
                changed.add(fd.frame_id)
        return changed


def read_digest(fd):
    """The digest of a frame document read now, in its isolated world; None when it cannot be
    read (the frame gone, navigated, or its process ended)."""
    try:
        d = fd.world.run(SCAN_JS, {"mode": "digest", "max_nodes": SCAN_NODES_MAX}).get("digest")
    except Exception:
        return None
    return d


_TOKEN = re.compile(r"[a-z][a-z0-9-]{0,23}|\?")


def _diag(res):
    """The scan's diagnostic, checked again here: known reasons, bounded tokens and numbers."""
    def num(v):
        return int(v) if isinstance(v, (int, float)) and not isinstance(v, bool) and abs(v) < 1e6 else 0

    def token(v):
        return v if isinstance(v, str) and (v == "" or _TOKEN.fullmatch(v)) else "?"
    left = res.get("left")
    left = {k: num(v) for k, v in left.items() if k in LEFT_REASONS} if isinstance(left, dict) else {}
    cand = []
    for c in res.get("cand") or ():
        if len(cand) >= DIAG_MAX or not isinstance(c, dict) or c.get("why") not in LEFT_REASONS:
            continue
        b = c.get("b")
        ac = c.get("ac")
        cand.append({"t": token(c.get("t")), "r": token(c.get("r")), "c": token(c.get("c")),
                     "ac": ac if ac in ("", "true", "false", "mixed", "?") else "?", "ad": 1 if c.get("ad") else 0,
                     "ti": None if c.get("ti") is None else num(c.get("ti")),
                     "b": tuple(num(v) for v in b[:4]) if isinstance(b, list) and len(b) == 4 else None,
                     "why": c["why"]})
    return left, cand


LABEL_COUNTS = ("labels", "with_regions")
LABEL_MAPS = {"kinds": ("checkbox", "radio", "button"),
              "excluded": ("no control", "other control", "disabled control", "control not eligible"),
              "invisible_controls": ("hidden", "opacity 0", "tiny"),
              "invisible_labelled": ("no box", "hidden", "opacity 0", "tiny")}


def _labels(d):
    """The scan's label counters (D-225), checked again here: known keys and bounded numbers only."""
    def num(v):
        return int(v) if isinstance(v, (int, float)) and not isinstance(v, bool) and 0 <= v < 1e6 else 0
    d = d if isinstance(d, dict) else {}
    out = {k: num(d.get(k)) for k in LABEL_COUNTS}
    for k, keys in LABEL_MAPS.items():
        m = d.get(k) if isinstance(d.get(k), dict) else {}
        out[k] = {x: num(m.get(x)) for x in keys if num(m.get(x))}
    return out


def report(sc):
    """The diagnostic lines of one capture's frames (log only, D-215): per frame document read,
    its size, its regions, the elements that look like controls left out by reason, and the first
    of them described (tag, role, cursor, ARIA state, tabindex, box in the frame's px)."""
    lines = []
    for i, fd in enumerate(sc.docs):
        if i >= DIAG_DOCS_MAX:
            lines.append(f"frames: +{len(sc.docs) - i} more frame documents without a diagnostic")
            break
        cs = []
        for c in fd.cand:
            d = c["t"] + (f" role={c['r']}" if c["r"] else "") + f" cursor={c['c']}"
            d += f" aria-checked={c['ac']}" if c["ac"] else ""
            d += " aria-disabled" if c["ad"] else ""
            d += f" tabindex={c['ti']}" if c["ti"] is not None else ""
            d += f" {c['b'][2]}x{c['b'][3]}@{c['b'][0]},{c['b'][1]}" if c["b"] else " no box"
            cs.append(f"{d}: {c['why']}")
        lines.append(f"frames: document {i + 1} (depth {fd.depth}, {round(fd.size[0])}x{round(fd.size[1])}"
                     f"{', not read whole' if fd.over else ''}): {len(fd.items)} elements with regions, "
                     f"left out {dict(sorted(fd.left.items())) or '{}'}" + ("; " + "; ".join(cs) if cs else ""))
    return lines


def _owners(world, res, dx=0.0, dy=0.0):
    nodes = world.nodes("globalThis.__swScan", GROUP)
    out = []
    for o in res.get("owners", ()):
        nd = nodes.get(o["i"])
        if nd is None:
            continue
        b, br = o["box"], o["border"]
        out.append(Owner(nd[0], nd[1], (b[0] + dx, b[1] + dy, b[2], b[3]), (br[0] + dx, br[1] + dy, br[2], br[3]),
                         o.get("eff") or ""))
    return out, nodes


def scan(page, cdp, sessions, budget_s=SCAN_BUDGET_S):
    """The frames of the page shown in the tab (after the capture's snapshot)."""
    sc = FrameScan()
    t_end = time.monotonic() + budget_s
    main = World.of(cdp)
    res = main.run(SCAN_JS, {"mode": "owners", "max_nodes": SCAN_NODES_MAX, "max_items": 0})
    sc.owners, _ = _owners(main, res, res.get("sx", 0), res.get("sy", 0))
    main.release(GROUP)
    # nearest the top of the page first, as the frame bitmaps are planned
    for o in sorted(sc.owners, key=lambda o: (o.border[1], o.border[0])):
        _read(sc, page, cdp, sessions, o, 1, t_end)
    return sc


def _read(sc, page, parent, sessions, owner, depth, t_end):
    if owner.eff:
        owner.why = owner.eff
        return
    if not owner.frame_id:
        owner.why = "no frame"
        return
    if len(sc.docs) >= FRAME_DOCS_MAX:
        owner.why = "over the frame cap"
        return
    if time.monotonic() > t_end:
        owner.why = "no time left"
        return
    try:
        s = sessions.session_for(page, parent, owner.frame_id)
        if s is None:
            owner.why = "no session"
            return
        loader = frame_loader(s, owner.frame_id)
        w = World.of(s, owner.frame_id)
        w.fresh()
        res = w.run(SCAN_JS, {"mode": "full", "max_nodes": SCAN_NODES_MAX, "max_items": FRAME_REGIONS_MAX,
                              "diag_max": DIAG_MAX})
        fd = FrameDoc(owner.frame_id, loader, w, depth)
        fd.left, fd.cand = _diag(res)
        fd.size, fd.scroll = (res["w"], res["h"]), (res["sx"], res["sy"])
        fd.digest, fd.over = res["digest"], bool(res.get("over"))
        fd.owners, nodes = _owners(w, res)
        fd.labels = _labels(res.get("labels"))
        for it in res.get("items", ()):
            nd = nodes.get(it["i"])
            if nd is None:
                continue
            ctl = None
            if it.get("c") is not None:             # D-225: a label's control
                cn = nodes.get(it["c"])
                if cn is None:
                    continue
                ctl = cn[0]
            fd.items.append((it["k"], it["f"], it["href"], [tuple(r) for r in it["rects"]], nd[0], ctl))
        w.release(GROUP)
    except Exception as e:
        owner.why = f"not read ({type(e).__name__})"
        return
    owner.doc = fd
    sc.docs.append(fd)
    if depth < DEPTH_MAX:
        for ch in fd.owners:
            _read(sc, page, s, sessions, ch, depth + 1, t_end)
    else:
        for ch in fd.owners:
            ch.why = "deeper than the frame depth"
