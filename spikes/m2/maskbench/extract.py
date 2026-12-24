"""Mask extraction study and data pack for the Win32 mask benchmark (3.4a).

Two ways to obtain a mask for an element that Chromium painted:

- inferred: from the flattened screenshot (what checkpoint 3.1 crops): the background
  is part of the pixels, so the coverage is estimated by projecting each pixel on the
  line between a guessed background (most common border colour) and the farthest
  colour (server/tests/maskstudy.py). Works only over a flat background, and an
  anti-aliased edge over a non-flat one is wrong by construction;
- genuine: the element painted alone over a transparent background. Everything else
  is hidden with visibility (no layout change), the page's own backgrounds are made
  transparent, and Emulation.setDefaultBackgroundColorOverride (browser_protocol.json:
  optional DOM.RGBA color) sets a transparent default; Page.captureScreenshot then
  returns a PNG with Chromium's own alpha. No background is baked in.

For each item the script reports whether it is single-coloured (a mask with one colour
fits), the error of the inferred coverage against the genuine one, and the fidelity of
1, 2 and 4-bpp masks composed over five backgrounds, against the exact composition of
the genuine pixels. It writes MASKS.PAK for MASKBENCH.EXE and REF.JSN (the expected
compositions are recomputed by analyze.py).

Usage (from the repository root):
  .venv/bin/python spikes/m2/maskbench/extract.py OUTDIR            # the fixture
  .venv/bin/python spikes/m2/maskbench/extract.py OUTDIR --live URL  # statistics only
"""
import base64
import functools
import http.server
import io
import json
import os
import struct
import sys
import threading

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "server"))
sys.path.insert(0, os.path.join(ROOT, "server", "tests"))

MARGIN = 2              # px around an element's box: ink that overflows it (MathML)
SINGLE = 24             # 95th percentile colour distance (0-255) for a single colour
W, H = 640, 400

ISOLATE_CSS = """html, body { background: transparent !important; }
body * { visibility: hidden !important; }
[data-item], [data-item] * { visibility: visible !important; }"""

# Second way, where the first paints nothing (seen with Wikipedia's MathML, whose
# content stays unpainted under a hidden ancestor although its computed visibility is
# visible): only the backgrounds are removed. Overlapping content then stays in.
TRANSPARENT_CSS = "html, body, body * { background: transparent !important; }"

ITEMS_JS = """(sel) => {
  const els = sel ? [...document.querySelectorAll(sel)] : [...document.querySelectorAll('[data-item]')];
  return els.map((e, i) => {
    if (sel) e.setAttribute('data-item', 'live' + i);
    const r = e.getBoundingClientRect();
    return [e.getAttribute('data-item'), r.left + scrollX, r.top + scrollY, r.width, r.height];
  });
}"""


# ----------------------------------------------------------------- backgrounds

BACKGROUNDS = ["white", "cream", "dark", "gradient", "stripes"]


def background(kind, w, h):
    """The benchmark's backgrounds (same definition as bg_pixel() in maskbench.c), as
    float RGB arrays (h, w, 3)."""
    y, x = np.mgrid[0:h, 0:w]
    if kind == "white":
        c = np.broadcast_to([255, 255, 255], (h, w, 3))
    elif kind == "cream":
        c = np.broadcast_to([255, 248, 220], (h, w, 3))
    elif kind == "dark":
        c = np.broadcast_to([34, 51, 68], (h, w, 3))
    elif kind == "gradient":
        t = (x * 256 // max(w, 1))[..., None]            # integer ramp, as in C
        c = 255 - (255 - np.array([153, 204, 255])) * t // 256     # numerator >= 0: C rounds alike
    else:
        on = (((x + y) // 6) % 2)[..., None]
        c = np.where(on, np.array([170, 119, 68]), np.array([204, 153, 102]))
    return np.array(c, dtype=float)


# ----------------------------------------------------------------- capture

def serve(directory):
    handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=directory)
    handler.log_message = lambda *a: None
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


def shot(cdp, w, h, transparent=False):
    if transparent:
        cdp.send("Emulation.setDefaultBackgroundColorOverride", {"color": {"r": 0, "g": 0, "b": 0, "a": 0}})
    try:
        r = cdp.send("Page.captureScreenshot", {"format": "png", "captureBeyondViewport": True,
                                                "clip": {"x": 0, "y": 0, "width": w, "height": h, "scale": 1}})
    finally:
        if transparent:
            cdp.send("Emulation.setDefaultBackgroundColorOverride", {})
    return Image.open(io.BytesIO(base64.b64decode(r["data"])))


def capture(url, selector=None, limit=60, max_y=8000):
    from browsing.chromium import Browser
    from browsing.netguard import Policy
    from urllib.parse import urlsplit
    p = urlsplit(url)
    allow = [(p.hostname, p.port)] if p.hostname == "127.0.0.1" else []
    b = Browser(Policy(allow), W, H)
    try:
        b.page.goto(url, wait_until="load", timeout=60000)
        b.page.evaluate("document.fonts.ready.then(() => 0)")
        b.page.wait_for_timeout(500)
        items = b.page.evaluate(ITEMS_JS, selector)
        items = [it for it in items if it[3] >= 4 and it[4] >= 4 and it[2] < max_y][:limit]
        dw = int(b.page.evaluate("document.documentElement.scrollWidth"))
        dh = min(int(b.page.evaluate("document.documentElement.scrollHeight")), max_y + 600)
        flat = shot(b.cdp, dw, dh).convert("RGB")
        tag = b.page.add_style_tag(content=TRANSPARENT_CSS)
        b.page.wait_for_timeout(100)
        bare = shot(b.cdp, dw, dh, transparent=True)
        tag.evaluate("t => t.remove()")
        b.page.add_style_tag(content=ISOLATE_CSS)
        b.page.wait_for_timeout(100)
        moved = b.page.evaluate(ITEMS_JS, None)
        alone = shot(b.cdp, dw, dh, transparent=True)
    finally:
        b.close()
    same = {m[0]: m[1:] for m in moved}
    stable = all(same.get(it[0]) == it[1:] for it in items)
    out = []
    for name, x, y, w, h in items:
        x0, y0 = max(0, int(x) - MARGIN), max(0, int(y) - MARGIN)
        x1, y1 = min(dw, int(np.ceil(x + w)) + MARGIN), min(dh, int(np.ceil(y + h)) + MARGIN)
        a = np.asarray(alone.crop((x0, y0, x1, y1)).convert("RGBA"), dtype=float)
        how = "isolated"
        if a[..., 3].sum() < 255:
            a = np.asarray(bare.crop((x0, y0, x1, y1)).convert("RGBA"), dtype=float)
            how = "backgrounds"
        out.append((name, np.asarray(flat.crop((x0, y0, x1, y1)), dtype=float), a, how))
    return out, stable, alone.mode


# ----------------------------------------------------------------- analysis

def genuine(rgba):
    """(alpha 0..1, colour (r, g, b), single-coloured?) from an unpremultiplied RGBA
    capture of the element alone."""
    a = rgba[..., 3] / 255
    rgb = rgba[..., :3]
    wsum = a.sum()
    if wsum < 1e-6:
        return a, np.array([0.0, 0.0, 0.0]), False
    col = (rgb * a[..., None]).sum(axis=(0, 1)) / wsum
    sel = a > 0.25
    d = np.sqrt(((rgb[sel] - col) ** 2).sum(-1)) if sel.any() else np.zeros(1)
    return a, col, bool(np.percentile(d, 95) <= SINGLE)


def inferred(flat):
    import maskstudy
    r = maskstudy.two_tone(flat.astype(np.uint8))
    if r is None:
        return None
    bg, fg, t = r
    return t, fg, bg


def quant(a, bits):
    levels = (1 << bits) - 1
    if bits == 1:
        return (a >= 0.5).astype(np.uint8), 1
    return np.round(a * levels).astype(np.uint8), levels


def compose(bg, cov, col):
    return bg * (1 - cov[..., None]) + col * cov[..., None]


def err(a, b):
    e = np.abs(a - b).max(axis=-1)
    return float(e.mean()), float((e > 48).mean())


def to555(px):
    q = np.clip(np.round(px), 0, 255).astype(np.uint16) >> 3
    return q, ((q << 3) | (q >> 2)).astype(float)


def analyse(items):
    rows = []
    for name, flat, rgba, how in items:
        h, w = flat.shape[:2]
        a, col, single = genuine(rgba)
        rec = {"item": name, "w": w, "h": h, "single": single, "painted": bool(a.sum() >= 1), "isolation": how,
               "colour": [int(round(v)) for v in col], "coverage_px": float(a.sum())}
        inf = inferred(flat)
        rec["inferred_two_tone"] = inf is not None
        if inf is not None:
            t = inf[0]
            d = np.abs(t - a)
            rec["inferred_err"] = float(d.mean())
            rec["inferred_bad"] = float((d > 0.25).mean())
        # fidelity over each background: the exact composition of the genuine pixels
        # against what each representation would show
        rgb = rgba[..., :3]
        fid = {}
        for kind in BACKGROUNDS:
            bg = background(kind, w, h)
            exact = compose(bg, a, rgb)
            res = {"rgb555": err(to555(flat)[1], exact)}     # opaque crop: its own background
            for bits in (1, 2, 4):
                q, lv = quant(a, bits)
                res[f"mask{bits}"] = err(compose(bg, q / lv, col), exact)
            q, lv = quant(a, 2)
            res["mask2_dither"] = err(compose(bg, dither(q), col), exact)
            fid[kind] = res
        rec["fidelity"] = fid
        rows.append(rec)
    return rows


BAYER2 = np.array([[0, 2], [3, 1]])


def dither(q2):
    """2-bpp coverage (0..3) to 1 bit with a 2x2 ordered dither (as maskbench.c)."""
    h, w = q2.shape
    y, x = np.mgrid[0:h, 0:w]
    return (q2 > BAYER2[y % 2, x % 2]).astype(float)


# ----------------------------------------------------------------- pack

def stride(w, bpp):
    return (w * bpp + 31) // 32 * 4


def pack_bits(q, bits):
    """Bottom-up DIB rows, most significant bits first, padded to 32 bits."""
    h, w = q.shape
    s, per = stride(w, bits), 8 // bits
    full = np.zeros((h, s * per), dtype=np.uint8)
    full[:, :w] = q
    shifts = np.array([8 - bits * (k + 1) for k in range(per)], dtype=np.uint8)
    rows = (full.reshape(h, s, per) << shifts).sum(axis=2, dtype=np.uint16).astype(np.uint8)
    return rows[::-1].tobytes()


def pack555(px):
    q, _ = to555(px)
    h, w = q.shape[:2]
    v = (q[..., 0] << 10) | (q[..., 1] << 5) | q[..., 2]
    full = np.zeros((h, stride(w, 16) // 2), dtype="<u2")
    full[:, :w] = v
    return full[::-1].tobytes()


def write_pack(path, items, rows):
    """MASKS.PAK: "SWMP", u16 version 1, u16 count; per item: name[12], u16 w, u16 h,
    u8 r, g, b, flags (1 single-coloured); then RGB555, mask1, mask2, mask4 (bottom-up
    DIB rows, 32-bit aligned)."""
    with open(path, "wb") as f:
        f.write(b"SWMP" + struct.pack("<HH", 1, len(items)))
        for (name, flat, rgba, _), rec in zip(items, rows):
            h, w = flat.shape[:2]
            a = rgba[..., 3] / 255
            r, g, b = rec["colour"]
            f.write(name.encode()[:12].ljust(12, b"\0") + struct.pack("<HHBBBB", w, h, r, g, b,
                                                                    1 if rec["single"] else 0))
            f.write(pack555(flat))
            for bits in (1, 2, 4):
                f.write(pack_bits(quant(a, bits)[0], bits))


def main():
    from tests import ownhome
    ownhome.enter()                 # never the account's own home (D-256)
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    if "--live" in sys.argv:
        for url in sys.argv[sys.argv.index("--live") + 1:]:
            items, stable, mode = capture(url, selector="svg, img, canvas, math", limit=60)
            rows = analyse(items)
            summary(url, rows, stable, mode)
        return
    srv = serve(HERE)
    try:
        items, stable, mode = capture(f"http://127.0.0.1:{srv.server_address[1]}/masks.html")
    finally:
        srv.shutdown()
    rows = analyse(items)
    write_pack(os.path.join(out, "MASKS.PAK"), items, rows)
    for name, flat, rgba, _ in items:
        Image.fromarray(rgba.astype(np.uint8), "RGBA").save(os.path.join(out, f"alone_{name}.png"))
        Image.fromarray(flat.astype(np.uint8)).save(os.path.join(out, f"flat_{name}.png"))
    with open(os.path.join(out, "REF.JSN"), "w") as f:
        json.dump(rows, f, indent=1)
    summary("fixture", rows, stable, mode)


def summary(what, rows, stable, mode):
    print(f"\n{what}: {len(rows)} items; layout unchanged by isolation: {stable}; alpha capture mode {mode}")
    print("  error against the exact composition, mean of the largest channel (0-255): white | worst background")
    print(f"  {'item':12} {'w x h':>9} {'single':>6} {'inferred':>9} {'inf err':>8} "
          + " ".join(f"{m:>13}" for m in ("rgb555", "mask1", "mask2", "mask4", "mask2_dither")))
    for r in rows:
        inf = f"{r['inferred_err']:.3f}/{100 * r['inferred_bad']:.0f}%" if r["inferred_two_tone"] else "-"
        # worst background for each representation (mean error / share > 48)
        cols = []
        for m in ("rgb555", "mask1", "mask2", "mask4", "mask2_dither"):
            white = r["fidelity"]["white"][m][0]
            worst = max(f[m][0] for f in r["fidelity"].values())
            cols.append(f"{white:5.1f} | {worst:5.1f}")
        print(f"  {r['item'][:12]:12} {r['w']:4}x{r['h']:<4} {str(r['single']) if r['painted'] else 'empty':>6} "
              f"{str(r['inferred_two_tone']):>9} {inf:>8} " + " ".join(f"{c:>13}" for c in cols))
    p = [r for r in rows if r["painted"]]
    single = [r for r in p if r["single"]]
    inf = [r for r in p if r["inferred_two_tone"]]
    errs = [r["inferred_err"] for r in inf]
    false_pos = [r for r in inf if not r["single"]]
    fb = sum(1 for r in p if r["isolation"] == "backgrounds")
    print(f"  isolated by visibility {len(p) - fb}, by transparent backgrounds only {fb} (may include"
          f" overlapping content)")
    print(f"  painted alone {len(p)} of {len(rows)} (the others paint nothing by themselves: hidden"
          f" or covered elements); single-colour {len(single)}; inferred two-tone {len(inf)};"
          f" single but not inferred {len([r for r in single if not r['inferred_two_tone']])};"
          f" inferred but not single {len(false_pos)}"
          f" (coverage error up to {max([r['inferred_err'] for r in false_pos] or [0]):.2f});"
          f" inferred coverage error mean {sum(errs) / max(len(errs), 1):.3f}")


if __name__ == "__main__":
    main()
