"""Fidelity comparison: Chromium's rendering of a page beside the Splitweb conversion.

Usage (from server/, needs the Chromium sandbox prerequisite of docs/RUNNING.md):
  ../.venv/bin/python tests/compare.py OUTDIR URL [URL ...] [--width 640 --height 400]
      [--crop 2400] [--resize 800x500] [--allow-test-origin 127.0.0.1:8097]

For each URL, in one sandboxed Chromium behind the network guard (as the browsing
server), it writes into OUTDIR:
  NN-site.png    the page as Chromium draws it, fonts not mapped (what the site intends);
  NN-mapped.png  the same after the font mapping the conversion applies (what is
                 converted);
  NN-split.png   the converted Page drawn on the host (tests/render.py: Liberation glyphs,
                 no layers; not the Windows 98 renderer);
  NN-pair.png    mapped and split side by side;
and prints one JSON line: conversion statistics, DOM diagnostics (features the
conversion does not draw) and, with --resize, the timings of a relayout at the new size
broken into its steps. Pages are cut at --crop px. Live sites differ between loads;
the output describes one load.
"""
import argparse
import io
import json
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

# What the conversion leaves out or simplifies, counted in the page as loaded.
DIAG_JS = r"""() => {
  const c = {elements: 0, bg_url: 0, bg_gradient: 0, bg_url_area: 0, svg: 0, svg_inline_small: 0,
             canvas: 0, iframe: 0, iframe_area: 0, mask: 0, pseudo_content: 0,
             pseudo_icon: 0, fixed: 0, sticky: 0, z_index: 0, negative_z: 0, transform: 0,
             opacity: 0, radius: 0, shadow: 0, math: 0, mathml: 0, katex: 0, mathjax: 0,
             img: 0, img_unloaded: 0, img_svg_src: 0, text_chars: 0, non1252: 0};
  const non = {};
  const W1252 = "€‚ƒ„…†‡ˆ‰Š‹ŒŽ" +
                "‘’“”•–—˜™š›œžŸ";
  const area = r => Math.max(0, r.width) * Math.max(0, r.height);
  for (const el of document.querySelectorAll('*')) {
    c.elements++;
    const s = getComputedStyle(el);
    if (s.display === 'none') continue;
    const bi = s.backgroundImage;
    if (bi && bi !== 'none') {
      if (bi.includes('url(')) { c.bg_url++; c.bg_url_area += area(el.getBoundingClientRect()); }
      if (bi.includes('gradient')) c.bg_gradient++;
    }
    const tag = el.tagName;
    if (tag === 'svg' && !(el.parentElement && el.parentElement.closest('svg'))) {
      c.svg++;
      const r = el.getBoundingClientRect();
      if (r.width <= 32 && r.height <= 32) c.svg_inline_small++;
    }
    if (tag === 'CANVAS') c.canvas++;
    if (tag === 'IFRAME') { c.iframe++; c.iframe_area += area(el.getBoundingClientRect()); }
    if (tag === 'IMG') {
      c.img++;
      if (!el.complete || el.naturalWidth === 0) c.img_unloaded++;
      if (/\.svg(\?|$)/i.test(el.currentSrc || el.src)) c.img_svg_src++;
    }
    if (tag === 'math') c.mathml++;
    if (el.classList.contains('katex')) c.katex++;
    if (tag.startsWith('MJX-') || el.classList.contains('MathJax')) c.mathjax++;
    if (el.classList.contains('mwe-math-element')) c.math++;
    const m = s.maskImage || s.webkitMaskImage;
    if (m && m !== 'none') c.mask++;
    for (const p of ['::before', '::after']) {
      const ps = getComputedStyle(el, p);
      if (ps.content && ps.content !== 'none' && ps.content !== 'normal' && ps.content !== '""') {
        c.pseudo_content++;
        if (/[-]/.test(ps.content) || (ps.maskImage && ps.maskImage !== 'none') ||
            (ps.backgroundImage && ps.backgroundImage !== 'none')) c.pseudo_icon++;
      }
    }
    if (s.position === 'fixed') c.fixed++;
    if (s.position === 'sticky') c.sticky++;
    if (s.zIndex !== 'auto') { c.z_index++; if (parseInt(s.zIndex) < 0) c.negative_z++; }
    if (s.transform !== 'none') c.transform++;
    if (parseFloat(s.opacity) < 1) c.opacity++;
    if (s.borderTopLeftRadius !== '0px') c.radius++;
    if (s.boxShadow !== 'none') c.shadow++;
  }
  const w = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
  for (let n = w.nextNode(); n; n = w.nextNode()) {
    for (const ch of n.data) {
      if (/\s/.test(ch)) continue;
      c.text_chars++;
      const k = ch.codePointAt(0);
      if (k > 0xff && !W1252.includes(ch)) { c.non1252++; non[ch] = (non[ch] || 0) + 1; }
    }
  }
  c.bg_url_area = Math.round(c.bg_url_area);
  c.iframe_area = Math.round(c.iframe_area);
  c.top_non1252 = Object.entries(non).sort((a, b) => b[1] - a[1]).slice(0, 25)
    .map(([k, v]) => k + ' U+' + k.codePointAt(0).toString(16).toUpperCase().padStart(4, '0') + ' ' + v);
  return c;
}"""


def parse_origin(s):
    host, _, port = s.rpartition(":")
    return host.strip("[]"), int(port)


def shot(page, crop):
    from PIL import Image
    data = page.screenshot(full_page=True, type="png", animations="disabled", caret="hide")
    img = Image.open(io.BytesIO(data)).convert("RGB")
    return img.crop((0, 0, img.width, min(img.height, crop)))


def protocol_bytes(page, a):
    """The document as the session would send it to a fresh Win32 client (swcore
    build(): document budget, image cache, fonts): bytes and the counts it reports."""
    from collections import OrderedDict
    from swcore.session import P, Session
    s = Session.__new__(Session)
    s.features, s.faces = [P.F_STICKY], set(range(1, 13))
    s.budget, s.image_cache, s.fmt = 838860, a.image_cache, a.format
    s.cache, s.used, s.next_image, s.fonts, s.revision = OrderedDict(), 0, 1, {}, 0
    s.cmax, s.vw = 65536, a.width
    frames, objs, st = Session.build(s, page, page.url)
    images = sum(len(f) for f in frames if int.from_bytes(f[4:6], "little") in (P.REGISTER_IMAGE, P.IMAGE_DATA))
    return {"bytes": sum(len(f) for f in frames), "image_bytes": images, "objects": len(objs),
            "document_cost": sum(P.document_cost(o) for o in objs), "image_cache_used": s.used, **st}


def side_by_side(a, b):
    from PIL import Image
    out = Image.new("RGB", (a.width + b.width + 8, max(a.height, b.height)), (255, 0, 255))
    out.paste(a, (0, 0))
    out.paste(b, (a.width + 8, 0))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("out")
    ap.add_argument("urls", nargs="+")
    ap.add_argument("--width", type=int, default=640)
    ap.add_argument("--height", type=int, default=400)
    ap.add_argument("--crop", type=int, default=2400)
    ap.add_argument("--resize", default=None, metavar="WxH")
    ap.add_argument("--format", type=int, default=2,
                    help="pixel format of the bitmaps (PROTOCOL.md 4.1; default 2, RGB555, the Win32 client's)")
    ap.add_argument("--image-cache", type=int, default=3 * 1024 * 1024,
                    help="the client's image cache in bytes, the bitmap budget (default 3 MiB, the Win32 client's)")
    ap.add_argument("--save-capture", action="store_true",
                    help="also write NN-capture.pkl (the capture, for converting it again offline)")
    ap.add_argument("--no-site-shot", action="store_true",
                    help="skip NN-site.png (its full-page screenshot runs before the capture)")
    ap.add_argument("--allow-test-origin", type=parse_origin, action="append", default=[])
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)

    from browsing.chromium import Browser
    from browsing.convert import Converter, capture
    from browsing.fonts import Fonts
    from browsing.netguard import Policy
    from browsing.worker import RELAYOUT_MS, SETTLE_MAX_MS
    from playwright.sync_api import TimeoutError as PlaywrightTimeout
    from render import CLIENT_FACES, render

    fonts = Fonts()
    b = Browser(Policy(a.allow_test_origin), a.width, a.height)
    try:
        for i, url in enumerate(a.urls, 1):
            rec = {"url": url}
            b.fresh_page()
            t0 = time.monotonic()
            try:
                b.page.goto(url, wait_until="load", timeout=30000)
            except PlaywrightTimeout:
                rec["note"] = "load event not reached in 30 s"
            try:
                b.page.wait_for_load_state("networkidle", timeout=SETTLE_MAX_MS)
            except PlaywrightTimeout:
                pass
            rec["load_ms"] = int((time.monotonic() - t0) * 1000)
            rec["final_url"] = b.page.url
            rec["dom"] = b.page.evaluate(DIAG_JS)
            if not a.no_site_shot:
                shot(b.page, a.crop).save(os.path.join(a.out, f"{i:02d}-site.png"))
            cap, tm = capture(b.page, b.cdp)
            mapped = shot(b.page, a.crop)
            mapped.save(os.path.join(a.out, f"{i:02d}-mapped.png"))
            if a.save_capture:
                import pickle
                with open(os.path.join(a.out, f"{i:02d}-capture.pkl"), "wb") as f:
                    pickle.dump({k: v for k, v in cap.items() if k != "screenshot_img"}, f)
            t1 = time.monotonic()
            conv = Converter(fonts, CLIENT_FACES, a.format, [], image_budget=a.image_cache)
            conv.prepare(cap)
            page, st = conv.to_page(cap, cap["url"])
            tm["convert_ms"] = int((time.monotonic() - t1) * 1000)
            rec["protocol"] = protocol_bytes(page, a)
            rec["capture"], rec["stats"] = tm, st
            rec["page_px"] = [page.w // 64, page.h // 64]
            rec["objects"] = len(page.objects)
            rec["image_bytes"] = sum(len(d) for _, _, d in page.images.values())
            split = render(page, fonts, fmt=a.format, height=min(page.h // 64, a.crop))
            split.save(os.path.join(a.out, f"{i:02d}-split.png"))
            side_by_side(mapped, split).save(os.path.join(a.out, f"{i:02d}-pair.png"))
            if a.resize:
                rw, rh = (int(v) for v in a.resize.lower().split("x"))
                r = {}
                t0 = time.monotonic()
                b.resize(rw, rh)
                b.page.wait_for_timeout(RELAYOUT_MS)
                r["resize_wait_ms"] = int((time.monotonic() - t0) * 1000)
                cap2, tm2 = capture(b.page, b.cdp)
                r.update(tm2)
                t1 = time.monotonic()
                conv = Converter(fonts, CLIENT_FACES, a.format, [], image_budget=a.image_cache)
                conv.prepare(cap2)
                page2, _ = conv.to_page(cap2, cap2["url"])
                r["convert_ms"] = int((time.monotonic() - t1) * 1000)
                r["objects"] = len(page2.objects)
                r["image_bytes"] = sum(len(d) for _, _, d in page2.images.values())
                r["total_ms"] = int((time.monotonic() - t0) * 1000)
                rec["relayout"] = r
                b.resize(a.width, a.height)
                b.page.wait_for_timeout(RELAYOUT_MS)
            rec["chromium_mb"] = b.memory_kib() // 1024
            print(json.dumps(rec, ensure_ascii=False), flush=True)
    finally:
        b.close()


if __name__ == "__main__":
    main()
