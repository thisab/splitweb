"""Fidelity comparison: Chromium's rendering of a page beside the Splitweb conversion.

Usage (from server/, needs the Chromium sandbox prerequisite of docs/RUNNING.md):
  ../.venv/bin/python tests/compare.py OUTDIR URL [URL ...] [--width 640 --height 400]
      [--crop 2400] [--resize 800x500] [--modes full,bands] [--band-merge-px N]
      [--waits fixed,settle] [--allow-test-origin 127.0.0.1:8097]

For each URL, in one sandboxed Chromium behind the network guard (as the browsing
server), it writes into OUTDIR:
  NN-site.png    the page as Chromium draws it, fonts not mapped (what the site intends);
  NN-mapped.png  the same after the font mapping the conversion applies (what is
                 converted);
  NN-split.png   the converted Page drawn on the host (tests/render.py: Liberation glyphs,
                 no layers; not the Windows 98 renderer);
  NN-pair.png    mapped and split side by side;
and prints one JSON line: DOM diagnostics (features the conversion does not draw) and,
per capture mode, timings, peak memory (this process and Chromium, sampled), bitmap
counts and protocol bytes; with several modes, whether their images and geometry are
identical; with --resize, a relayout per wait mode, with the bytes it costs in a session
that already holds the page. Pages are cut at --crop px. Live sites differ between loads;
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


def emulated_session(a):
    """A session state as for a fresh Win32 client (swcore build(): document budget,
    image limits and planner, fonts), to measure what documents cost on the wire. Its image
    table persists between documents, as in a real session."""
    from types import SimpleNamespace
    from swcore.session import P, Session
    from swcore import imgplan as G
    s = Session.__new__(Session)
    s.features, s.faces = [P.F_STICKY, P.F_DEFLATE, P.F_JPEG], set(range(1, 13))
    s.budget, s.fmt = 838860, a.format
    s.limits = limits_of(a)
    s.planner, s.fonts, s.revision = G.Planner(s.limits), {}, 0
    s.policy = policy_of(a)     # Session.build() reads the session's encoding policy (DEFLATE, JPEG)
    s.cmax, s.vw, s.a = 65536, a.width, SimpleNamespace(log_images=False)
    return s


def limits_of(a):
    from swcore import imgplan as G
    return G.Limits(1024, a.image_budget, a.decode_reserve, a.image_budget - a.decode_reserve,
                    a.image_budget)


def policy_of(a):
    from swcore import imgenc as E
    return E.Policy(a.format, deflate=True, jpeg=True)


def protocol_bytes(page, a, s=None):
    """Bytes and counts of page sent in session state s (a fresh one by default)."""
    from swcore.session import P, Session
    s = s or emulated_session(a)
    reused = sum(1 for k in {o["image_id"] for o in page.objects if o["op"] == P.DRAW_IMAGE}
                 if k in s.planner.bound)
    frames, objs, st = Session.build(s, page, page.url)
    images = sum(len(f) for f in frames if int.from_bytes(f[4:6], "little") in (P.REGISTER_IMAGE, P.IMAGE_DATA))
    return {"bytes": sum(len(f) for f in frames), "image_bytes": images, "objects": len(objs),
            "document_cost": sum(P.document_cost(o) for o in objs), "image_budget_used": s.planner.used(),
            "images_already_held": reused, **st}


class Peak:
    """Largest resident memory, sampled every 20 ms, of this process and of the
    browser's processes (their pids, as last listed by the Browser)."""
    def __init__(self, pids):
        import threading
        self.pids, self.self_kib, self.chromium_kib, self.stop_ = pids, 0, 0, False
        self.t = threading.Thread(target=self.run, daemon=True)
        self.t.start()

    def run(self):
        from browsing.chromium import proc_rss_kib
        while not self.stop_:
            self.self_kib = max(self.self_kib, proc_rss_kib(os.getpid()) or 0)
            self.chromium_kib = max(self.chromium_kib, sum(proc_rss_kib(p) or 0 for p in self.pids))
            time.sleep(0.02)

    def stop(self):
        self.stop_ = True
        self.t.join()
        return {"peak_self_mb": self.self_kib // 1024, "peak_chromium_mb": self.chromium_kib // 1024}


def extract(b, a, fonts, mode):
    """Captures and converts the page as loaded; mode "full" (one full-page screenshot)
    or "bands" (screenshots of the bitmap areas only)."""
    from browsing.convert import Converter, capture
    from render import CLIENT_FACES
    b.memory_kib()      # refreshes the pid list
    peak = Peak([p for _, p in b.pids])
    t0 = time.monotonic()
    cap, tm = capture(b.page, b.cdp, full_shot=(mode == "full"))
    t1 = time.monotonic()
    conv = Converter(fonts, CLIENT_FACES, policy_of(a), limits_of(a))
    # the page also serves the character measurements (D-098); the pixels come from
    # the full screenshot in "full" mode
    conv.prepare(cap, page=b.page, cdp=b.cdp)
    if mode in ("bands", "bands-pw") and conv.source is not None:
        conv.source.merge_px = a.band_merge_px
        conv.source.method = "playwright" if mode == "bands-pw" else "cdp"
    page, st = conv.to_page(cap, cap["url"])
    tm["convert_ms"] = int((time.monotonic() - t1) * 1000)       # band captures included
    tm["total_ms"] = int((time.monotonic() - t0) * 1000)
    for k in ("captures", "captured_px", "capture_ms"):
        tm[k] = st.get(k, 0)
    tm.update(peak.stop())
    return cap, page, st, tm


def diff(a, b):
    """How two geometries differ: counts of objects only in one, and a few of each."""
    from collections import Counter
    ca, cb = Counter(a), Counter(b)
    only_a, only_b = list((ca - cb).elements()), list((cb - ca).elements())
    show = lambda xs: [str(x)[:90] for x in xs[:4]]
    return {"only_first": len(only_a), "only_last": len(only_b),
            "first": show(only_a), "last": show(only_b)}


def geometry(page):
    """What a layout looks like, for comparing two of them: drawn objects' positions."""
    out = []
    for o in page.objects:
        if o["op"] == 0x0302:
            out.append(("T", o["x"], o["baseline"], o["text"]))
        elif o["op"] in (0x0301, 0x0303):
            out.append(("R" if o["op"] == 0x0301 else "I", tuple(o.get("bounds") or o.get("dest"))))
    return out


def side_by_side(a, b):
    from PIL import Image
    out = Image.new("RGB", (a.width + b.width + 8, max(a.height, b.height)), (255, 0, 255))
    out.paste(a, (0, 0))
    out.paste(b, (a.width + 8, 0))
    return out


def main():
    import ownhome
    ownhome.enter()
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("out")
    ap.add_argument("urls", nargs="+")
    ap.add_argument("--width", type=int, default=640)
    ap.add_argument("--height", type=int, default=400)
    ap.add_argument("--color-scheme", choices=("light", "dark"), default="light",
                    help="prefers-color-scheme for the context (the server uses light, D-111)")
    ap.add_argument("--crop", type=int, default=2400)
    ap.add_argument("--resize", default=None, metavar="WxH")
    ap.add_argument("--format", type=int, default=2,
                    help="pixel format of the bitmaps (PROTOCOL.md 4.1; default 2, RGB555, the Win32 client's)")
    ap.add_argument("--image-budget", type=int, default=3 * 1024 * 1024,
                    help="the client's image budget A in bytes (default 3 MiB)")
    ap.add_argument("--decode-reserve", type=int, default=1024 * 1024,
                    help="the client's decode reserve R in bytes (default 1 MiB)")
    ap.add_argument("--save-capture", action="store_true",
                    help="also write NN-capture.pkl (with mode full: for converting it again offline)")
    ap.add_argument("--modes", default="bands",
                    help="capture modes to run and compare, of: full (one full-page screenshot), "
                         "bands (the bitmap areas only, CDP), bands-pw (the same with Playwright's "
                         "screenshot); default bands, as the server")
    ap.add_argument("--band-merge-px", type=int, default=None,
                    help="bands are merged when the gap between them is below this many pixels "
                         "(default: the server's)")
    ap.add_argument("--waits", default="settle",
                    help="with --resize, waits to run and compare, of: fixed (300 ms), settle "
                         "(the server's); default settle")
    ap.add_argument("--no-site-shot", action="store_true",
                    help="skip NN-site.png (its full-page screenshot runs before the capture)")
    ap.add_argument("--allow-test-origin", type=parse_origin, action="append", default=[])
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    if a.band_merge_px is None:
        from browsing.bitmaps import BAND_MERGE_PX
        a.band_merge_px = BAND_MERGE_PX

    from browsing.chromium import Browser
    from browsing.fonts import Fonts
    from browsing.netguard import Policy
    from browsing.worker import RELAYOUT_MS, SETTLE_MAX_MS
    from playwright.sync_api import TimeoutError as PlaywrightTimeout
    from render import render

    fonts = Fonts()
    b = Browser(Policy(a.allow_test_origin), a.width, a.height, color_scheme=a.color_scheme)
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
            runs = {}
            for mode in a.modes.split(","):
                cap, page, st, tm = extract(b, a, fonts, mode)
                runs[mode] = (cap, page)
                rec[mode] = {"timing": tm, "bitmaps": st["bitmaps"], "kinds": st["bitmap_kinds"],
                             "reused": st["bitmap_reused"], "not_captured": st["not_captured"],
                             "protocol": protocol_bytes(page, a)}
            if len(runs) > 1:
                pages = [p for _, p in runs.values()]
                rec["same_images"] = all(set(p.images) == set(pages[0].images) for p in pages)
                rec["same_geometry"] = all(geometry(p) == geometry(pages[0]) for p in pages)
                rec["geometry_diff"] = diff(geometry(pages[0]), geometry(pages[-1]))
            cap, page = list(runs.values())[-1]
            st = rec[list(runs)[-1]]
            mapped = shot(b.page, a.crop)
            mapped.save(os.path.join(a.out, f"{i:02d}-mapped.png"))
            if a.save_capture and cap.get("screenshot"):
                import pickle
                with open(os.path.join(a.out, f"{i:02d}-capture.pkl"), "wb") as f:
                    pickle.dump(cap, f)
            rec["page_px"] = [page.w // 64, page.h // 64]
            split = render(page, fonts, fmt=a.format, height=min(page.h // 64, a.crop))
            split.save(os.path.join(a.out, f"{i:02d}-split.png"))
            side_by_side(mapped, split).save(os.path.join(a.out, f"{i:02d}-pair.png"))
            if a.resize:
                # A relayout as after RESIZE, with each way of waiting, in a session that
                # already holds this page: what the resize costs on the wire.
                import copy
                from browsing.worker import settle
                sess = emulated_session(a)
                protocol_bytes(page, a, sess)
                rw, rh = (int(v) for v in a.resize.lower().split("x"))
                rec["relayout"], geoms = {}, {}
                for wait in a.waits.split(","):
                    r = {}
                    t0 = time.monotonic()
                    b.resize(rw, rh)
                    if wait == "fixed":
                        b.page.wait_for_timeout(RELAYOUT_MS)
                    else:
                        settle(b.page)
                    r["wait_ms"] = int((time.monotonic() - t0) * 1000)
                    _, page2, st2, tm2 = extract(b, a, fonts, a.modes.split(",")[-1])
                    r["timing"] = tm2
                    r["total_ms"] = int((time.monotonic() - t0) * 1000)
                    r["bitmaps"], r["reused"] = st2["bitmaps"], st2["bitmap_reused"]
                    r["protocol"] = protocol_bytes(page2, a, copy.deepcopy(sess))
                    geoms[wait] = geometry(page2)
                    rec["relayout"][wait] = r
                    b.resize(a.width, a.height)
                    b.page.wait_for_timeout(RELAYOUT_MS)
                if len(geoms) > 1:
                    g = list(geoms.values())
                    rec["relayout"]["same_geometry"] = all(x == g[0] for x in g)
                    rec["relayout"]["geometry_diff"] = diff(g[0], g[-1])
            rec["chromium_mb"] = b.memory_kib() // 1024
            print(json.dumps(rec, ensure_ascii=False), flush=True)
    finally:
        b.close()


if __name__ == "__main__":
    main()
