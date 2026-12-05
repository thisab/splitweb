"""Milestone 0 analysis: rebuild each page from each data source and diff it
against Chromium's screenshot.

Each source is normalized into the same primitives (filled rect, border
side, text run, image region) and rendered with Pillow using the Liberation
fonts. Image-like regions (img, canvas, svg, video, iframe, background
images) are pasted from the screenshot ("oracle"): in the real system
they are bitmaps anyway, so the comparison isolates how well each source
describes text, boxes and borders.

Outputs, per site, in spikes/out/<slug>/:
  recon_<source>.png        reconstruction (full document, clipped to 16384px)
  compare_viewport.png      screenshot | domsnapshot | jswalker | layertree (first 600px)
and spikes/out/report.json + a markdown table printed on stdout.

Usage: .venv/bin/python spikes/analyze.py [slug ...]
"""
import json
import math
import re
import sys
from functools import lru_cache
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
OUT = HERE / "out"
FONT_DIR = Path("/usr/share/fonts/truetype/liberation")
IMAGE_TAGS = {"img", "canvas", "svg", "video", "iframe", "object", "embed"}
MAX_H = 16384

# ---------------------------------------------------------------- helpers

_rgb = re.compile(r"rgba?\(\s*([\d.]+)[,\s]+([\d.]+)[,\s]+([\d.]+)(?:\s*[,/]\s*([\d.]+%?))?\s*\)")


def css_color(v):
    """Return (r,g,b) blended over white, or None if transparent/unparseable."""
    if not v:
        return None
    m = _rgb.fullmatch(v.strip())
    if not m:
        return None
    r, g, b = (float(x) for x in m.group(1, 2, 3))
    a = m.group(4)
    a = 1.0 if a is None else (float(a[:-1]) / 100 if a.endswith("%") else float(a))
    return blend(r, g, b, a)


def skia_color(v):
    """'#AARRGGBB' -> (r,g,b) blended over white or None."""
    if not v or len(v) != 9:
        return None
    a, r, g, b = (int(v[i:i + 2], 16) for i in (1, 3, 5, 7))
    return blend(r, g, b, a / 255)


def blend(r, g, b, a):
    if a < 0.05:
        return None
    return tuple(int(round(c * a + 255 * (1 - a))) for c in (r, g, b))


@lru_cache(maxsize=None)
def font(family: str, size: int, bold: bool, italic: bool):
    fam = family.lower()
    first = fam.split(",")[0].strip().strip("\"'")
    if any(k in fam for k in ("monospace", "mono", "courier", "consolas", "menlo")):
        base = "LiberationMono"
    elif first in ("serif", "times", "times new roman", "georgia", "linux libertine", "libertine") or (
            "serif" in first and "sans" not in first):
        base = "LiberationSerif"
    else:
        base = "LiberationSans"
    suffix = {(False, False): "Regular", (True, False): "Bold", (False, True): "Italic", (True, True): "BoldItalic"}[(bold, italic)]
    return ImageFont.truetype(str(FONT_DIR / f"{base}-{suffix}.ttf"), max(1, size))


def px(v, default=0.0):
    try:
        return float(str(v).replace("px", ""))
    except ValueError:
        return default


def intersect(a, b):
    if a is None:
        return b
    if b is None:
        return a
    x, y = max(a[0], b[0]), max(a[1], b[1])
    x2, y2 = min(a[0] + a[2], b[0] + b[2]), min(a[1] + a[3], b[1] + b[3])
    return [x, y, max(0, x2 - x), max(0, y2 - y)]


def apply_transform(text, tt):
    if tt == "uppercase":
        return text.upper()
    if tt == "lowercase":
        return text.lower()
    if tt == "capitalize":
        return re.sub(r"\b(\w)", lambda m: m.group(1).upper(), text)
    return text


# ---------------------------------------------------------------- common model
# node: {parent, style: dict, rects: [[x,y,w,h]], tag, order}
# text: {node, style, x, y, w, h, text, adv|None, order}

class Model:
    def __init__(self, name):
        self.name = name
        self.nodes = {}
        self.texts = []
        self.stats = {}

    # effective clip, hidden flag and approximate stacking layer from ancestors
    def resolve(self):
        memo = {}

        def eff(nid):
            if nid in memo:
                return memo[nid]
            n = self.nodes.get(nid)
            if n is None:
                memo[nid] = (None, False, (0,))
                return memo[nid]
            memo[nid] = (None, False, (0,))  # cycle guard
            pclip, phidden, play = eff(n["parent"])
            st = n["style"]
            pos = st.get("position", "static")
            hidden = phidden or st.get("opacity") == "0"
            # clip that applies to this node's own box
            own_clip = None if pos == "fixed" else pclip
            layer = play
            z = st.get("z-index", "auto")
            if pos in ("fixed",):
                layer = (3,) + ((int(z),) if z.lstrip("-").isdigit() else (0,))
            elif pos != "static" and z.lstrip("-").isdigit():
                zi = int(z)
                layer = ((2, zi) if zi > 0 else (-1, zi) if zi < 0 else (1, 0))
            elif pos != "static" and play[0] < 1:
                layer = (1, 0)
            # clip passed to descendants
            child_clip = own_clip
            if (st.get("overflow-x", "visible") != "visible" or st.get("overflow-y", "visible") != "visible") \
                    and n["rects"] and n["tag"] not in ("html", "body", "#document"):
                child_clip = intersect(own_clip, n["rects"][0])
            n["clip"], n["hidden"], n["layer"] = own_clip, hidden, layer
            memo[nid] = (child_clip, hidden, layer)
            return memo[nid]

        for nid in list(self.nodes):
            eff(nid)
        for t in self.texts:
            cclip, hidden, layer = eff(t["node"])
            t["clip"], t["hidden"], t["layer"] = cclip, hidden, layer


def node_is_image(n):
    st = n["style"]
    bg = st.get("background-image", "none")
    return n["tag"] in IMAGE_TAGS or (bg and bg != "none")


def from_domsnapshot(snap) -> Model:
    m = Model("domsnapshot")
    S = snap["strings"]
    doc = snap["documents"][0]
    nodes, lay, tb = doc["nodes"], doc["layout"], doc["textBoxes"]
    props = json.loads((HERE / "out" / "_props.json").read_text())
    parent = nodes["parentIndex"]
    names = [S[i].lower() if i >= 0 else "" for i in nodes["nodeName"]]
    order = lay.get("paintOrders") or list(range(len(lay["nodeIndex"])))
    layout_of_node = {}
    for li, ni in enumerate(lay["nodeIndex"]):
        layout_of_node.setdefault(ni, li)
    # every DOM node gets an entry so ancestor chains pass through non-layout nodes
    for ni in range(len(parent)):
        li = layout_of_node.get(ni)
        style = {}
        rects = []
        if li is not None:
            style = {p: (S[v] if v >= 0 else "") for p, v in zip(props, lay["styles"][li])}
            rects = [lay["bounds"][li]]
        m.nodes[ni] = {"parent": parent[ni], "style": style, "rects": rects, "tag": names[ni],
                       "order": order[li] if li is not None else -1, "layout": li is not None}
    pseudo = 0
    for ni, n in m.nodes.items():
        if n["tag"].startswith("::"):
            pseudo += 1
    for k, li in enumerate(tb["layoutIndex"]):
        ni = lay["nodeIndex"][li]
        ti = lay["text"][li]
        if ti < 0:
            continue
        s = S[ti]
        txt = s[tb["start"][k]: tb["start"][k] + tb["length"][k]]
        x, y, w, h = tb["bounds"][k]
        m.texts.append({"node": ni, "style": m.nodes[ni]["style"], "x": x, "y": y, "w": w, "h": h,
                        "text": txt, "adv": None, "order": order[li], "transformed": True})
    m.stats = {"pseudo_with_layout": pseudo, "iframe_documents": len(snap["documents"]) - 1}
    return m


def from_jswalker(w) -> Model:
    m = Model("jswalker")
    props = w["props"]
    styles = [dict(zip(props, s)) for s in w["styles"]]
    for e in w["elements"]:
        m.nodes[e["id"]] = {"parent": e["p"], "style": styles[e["s"]], "rects": e["rects"], "tag": e["tag"],
                            "order": e["o"], "layout": True, "walker_clip": e["clip"]}
    for t in w["texts"]:
        m.texts.append({"node": t["p"], "style": styles[t["s"]], "x": t["x"], "y": t["y"], "w": t["w"], "h": t["h"],
                        "text": t["t"], "adv": t["adv"], "order": t["o"], "transformed": False})
    m.stats = {"pseudo_missed": w["pseudo"]}
    return m


# ---------------------------------------------------------------- rendering

class Canvas:
    def __init__(self, h, oracle):
        self.h = h
        self.img = Image.new("RGB", (800, h), "white")
        self.d = ImageDraw.Draw(self.img)
        self.oracle = oracle
        self.counts = {"rect": 0, "border": 0, "text_runs": 0, "chars": 0, "image": 0, "image_px": 0}

    def rect(self, r, color, clip=None):
        r = intersect(clip, r) if clip else r
        x, y, w, h = r
        if w <= 0 or h <= 0 or y > self.h or color is None:
            return
        self.d.rectangle([x, y, max(x, x + w - 1), max(y, y + h - 1)], fill=color)

    def image(self, r, clip=None):
        r = intersect(clip, r) if clip else r
        x, y, w, h = (int(round(v)) for v in r)
        x, y = max(0, x), max(0, y)
        w, h = min(w, 800 - x), min(h, self.h - y)
        if w <= 0 or h <= 0:
            return
        self.img.paste(self.oracle.crop((x, y, x + w, y + h)), (x, y))
        self.counts["image"] += 1
        self.counts["image_px"] += w * h

    def text(self, t, family, size, bold, italic, color, clip):
        if color is None or not t["text"].strip():
            return
        # draw into a scratch image covering the run, then paste only the part inside the clip
        box = intersect(clip, [t["x"], t["y"], t["w"] + 2, t["h"]]) if clip else [t["x"], t["y"], t["w"] + 2, t["h"]]
        bx, by = int(math.floor(box[0])), int(math.floor(box[1]))
        bw, bh = int(math.ceil(box[0] + box[2])) - bx, int(math.ceil(box[1] + box[3])) - by
        bx2, by2 = min(800, bx + bw), min(self.h, by + bh)
        bx, by = max(0, bx), max(0, by)
        if bx2 <= bx or by2 <= by:
            return
        sub = self.img.crop((bx, by, bx2, by2))
        d = ImageDraw.Draw(sub)
        f = font(family, size, bold, italic)
        asc, desc = f.getmetrics()
        base = t["y"] + (t["h"] - (asc + desc)) / 2 + asc - by
        txt = t["text"]
        if t["adv"]:
            x = t["x"] - bx
            for ch, a in zip(txt, t["adv"]):
                if not ch.isspace():
                    d.text((x, base), ch, font=f, fill=color, anchor="ls")
                x += a
        else:
            d.text((t["x"] - bx, base), txt, font=f, fill=color, anchor="ls")
        self.img.paste(sub, (bx, by))
        self.counts["text_runs"] += 1
        self.counts["chars"] += len(txt)


def render_model(m: Model, oracle: Image.Image, h: int) -> Canvas:
    m.resolve()
    c = Canvas(h, oracle)
    items = []
    for nid, n in m.nodes.items():
        if n["layout"] and n["rects"] and not n["hidden"] and n["style"].get("visibility", "visible") == "visible":
            items.append((n["layer"], n["order"], 0, nid, n))
    for i, t in enumerate(m.texts):
        if not t["hidden"] and t["style"].get("visibility", "visible") == "visible":
            items.append((t["layer"], t["order"], 1, i, t))
    # JS walker has no paint order: approximate CSS painting order with
    # (stacking layer, tree order). DOMSnapshot uses Chromium's paintOrders
    # directly, which already encodes stacking contexts.
    if m.name == "domsnapshot":
        items.sort(key=lambda it: (it[1], it[2]))
    else:
        items.sort(key=lambda it: (it[0], it[1], it[2]))
    for _, _, kind, _, o in items:
        st = o["style"]
        if kind == 0:
            clip = o.get("clip")
            if node_is_image(o):
                for r in o["rects"]:
                    c.image(r, clip)
                continue
            bgc = css_color(st.get("background-color"))
            for r in o["rects"]:
                if bgc:
                    c.rect(r, bgc, clip)
                    c.counts["rect"] += 1
                x, y, w, hh = r
                for side in ("top", "right", "bottom", "left"):
                    bw = px(st.get(f"border-{side}-width"))
                    bs = st.get(f"border-{side}-style", "none")
                    col = css_color(st.get(f"border-{side}-color"))
                    if bw <= 0 or bs in ("none", "hidden", "") or col is None:
                        continue
                    sr = {"top": [x, y, w, bw], "bottom": [x, y + hh - bw, w, bw],
                          "left": [x, y, bw, hh], "right": [x + w - bw, y, bw, hh]}[side]
                    c.rect(sr, col, clip)
                    c.counts["border"] += 1
        else:
            txt = o["text"] if o["transformed"] else apply_transform(o["text"], st.get("text-transform", "none"))
            o = dict(o, text=txt)
            c.text(o, st.get("font-family", "sans-serif"), int(round(px(st.get("font-size"), 16))),
                   px(st.get("font-weight"), 400) >= 600, st.get("font-style") == "italic",
                   css_color(st.get("color")), o.get("clip"))
    return c


def render_layertree(lt, oracle, h) -> Canvas:
    c = Canvas(h, oracle)
    blobs = 0
    for e in lt["layers"]:
        L = e["layer"]
        log = e.get("commandLog")
        if not log:
            continue
        T = L.get("transform") or [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
        # 2D affine (a, b, c, d, e, f): x' = a x + c y + e ; y' = b x + d y + f
        mat = (T[0], T[1], T[4], T[5], T[12] + L["offsetX"], T[13] + L["offsetY"])
        clip = None
        stack = []

        def mul(m1, m2):
            a1, b1, c1, d1, e1, f1 = m1
            a2, b2, c2, d2, e2, f2 = m2
            return (a1 * a2 + c1 * b2, b1 * a2 + d1 * b2, a1 * c2 + c1 * d2, b1 * c2 + d1 * d2,
                    a1 * e2 + c1 * f2 + e1, b1 * e2 + d1 * f2 + f1)

        def xr(r):
            pts = [(r["left"], r["top"]), (r["right"], r["top"]), (r["left"], r["bottom"]), (r["right"], r["bottom"])]
            tp = [(mat[0] * x + mat[2] * y + mat[4], mat[1] * x + mat[3] * y + mat[5]) for x, y in pts]
            xs, ys = [p[0] for p in tp], [p[1] for p in tp]
            return [min(xs), min(ys), max(xs) - min(xs), max(ys) - min(ys)]

        for cmd in log:
            meth, p = cmd["method"], cmd.get("params", {})
            if meth in ("save", "saveLayer"):
                stack.append((mat, clip))
            elif meth == "restore":
                if stack:
                    mat, clip = stack.pop()
            elif meth == "translate":
                mat = mul(mat, (1, 0, 0, 1, p["dx"], p["dy"]))
            elif meth == "scale":
                mat = mul(mat, (p["sx"], 0, 0, p["sy"], 0, 0))
            elif meth == "concat44":
                q = p["matrix44"]
                mat = mul(mat, (q[0], q[1], q[4], q[5], q[12], q[13]))
            elif meth in ("clipRect", "clipRRect", "clipPath"):
                if "Difference" in p.get("SkRegion::Op", ""):
                    continue
                r = p.get("rect") or p.get("rrect") or (p.get("path") or {}).get("bounds")
                if r:
                    clip = intersect(clip, xr(r))
            elif meth in ("drawRect", "drawRRect", "drawDRRect", "drawOval", "drawPath", "drawPaint"):
                paint = p.get("paint", {})
                col = skia_color(paint.get("color"))
                if meth == "drawPaint":
                    r = {"left": 0, "top": 0, "right": L["width"], "bottom": L["height"]}
                else:
                    r = p.get("rect") or p.get("rrect") or p.get("outer") or (p.get("path") or {}).get("bounds")
                if not r or col is None:
                    continue
                box = xr(r)
                if paint.get("styleName") == "Stroke":
                    sw = max(1, paint.get("strokeWidth", 1))
                    x, y, w, hh = box
                    for sr in ([x, y, w, sw], [x, y + hh - sw, w, sw], [x, y, sw, hh], [x + w - sw, y, sw, hh]):
                        c.rect(sr, col, clip)
                    c.counts["border"] += 1
                else:
                    c.rect(box, col, clip)
                    c.counts["rect"] += 1
            elif meth == "drawImageRect":
                c.image(xr(p["dst"]), clip)
            elif meth == "drawTextBlob":
                blobs += 1  # no glyphs or text in the log: cannot be drawn
    c.counts["text_blobs_undrawable"] = blobs
    return c


# ---------------------------------------------------------------- metrics

def diff_metrics(a: Image.Image, b: Image.Image, y0, y1):
    A = np.asarray(a.crop((0, y0, 800, y1)), dtype=np.int16)
    B = np.asarray(b.crop((0, y0, 800, y1)), dtype=np.int16)
    d = np.abs(A - B).max(axis=2)
    out = {"mismatch_px_pct": round(100 * float((d > 48).mean()), 2)}
    # coarse (8x8 block mean) comparison: tolerant to sub-glyph misplacement
    hh = (A.shape[0] // 8) * 8
    if hh:
        As = A[:hh].reshape(hh // 8, 8, 100, 8, 3).mean(axis=(1, 3))
        Bs = B[:hh].reshape(hh // 8, 8, 100, 8, 3).mean(axis=(1, 3))
        out["mismatch_8x8_pct"] = round(100 * float((np.abs(As - Bs).max(axis=2) > 24).mean()), 2)
    # "ink": non-white pixels in the screenshot reproduced (within tolerance)
    ink = A.min(axis=2) < 200
    out["ink_recall_pct"] = round(100 * float(((d <= 48) & ink).sum() / max(1, ink.sum())), 2)
    return out


def fixed_sticky(m: Model):
    pos = [n["style"].get("position") for n in m.nodes.values() if n["layout"]]
    return {"fixed": pos.count("fixed"), "sticky": pos.count("sticky")}


def analyze(slug):
    d = OUT / slug
    meta = json.loads((d / "meta.json").read_text())
    shot = Image.open(d / "screenshot_full.png").convert("RGB")
    h = min(shot.height, MAX_H)
    res = {"slug": slug, "final_url": meta["final_url"], "height": h, "sources": {}}
    canvases = {}

    snap = json.loads((d / "domsnapshot.json").read_text())
    ms = from_domsnapshot(snap)
    del snap
    canvases["domsnapshot"] = render_model(ms, shot, h)
    res["sources"]["domsnapshot"] = dict(ms.stats, **fixed_sticky(ms))

    walk = json.loads((d / "jswalker.json").read_text())
    mj = from_jswalker(walk)
    del walk
    canvases["jswalker"] = render_model(mj, shot, h)
    res["sources"]["jswalker"] = dict(mj.stats, **fixed_sticky(mj))

    lt = json.loads((d / "layertree.json").read_text())
    canvases["layertree"] = render_layertree(lt, shot, h)
    res["sources"]["layertree"] = {
        "sticky_layers": sum(1 for e in lt["layers"] if "stickyPositionConstraint" in e["layer"]),
        "layers_drawing": sum(1 for e in lt["layers"] if e.get("commandLog"))}

    for name, c in canvases.items():
        c.img.save(d / f"recon_{name}.png", optimize=True)
        src = res["sources"][name]
        src.update(c.counts)
        src["bytes"] = meta[name]["bytes"]
        src["ms"] = meta[name]["ms"]
        src["viewport"] = diff_metrics(shot, c.img, 0, min(600, h))
        src["full"] = diff_metrics(shot, c.img, 0, h)

    # side-by-side of the first viewport
    vh = min(600, h)
    sbs = Image.new("RGB", (800 * 4 + 30, vh + 20), (90, 90, 90))
    dr = ImageDraw.Draw(sbs)
    for i, (label, im) in enumerate([("screenshot", shot)] + [(k, v.img) for k, v in canvases.items()]):
        sbs.paste(im.crop((0, 0, 800, vh)), (i * 810, 20))
        dr.text((i * 810 + 4, 3), label, fill="white", font=font("sans", 13, True, False))
    sbs.save(d / "compare_viewport.png", optimize=True)
    return res


def main():
    slugs = sys.argv[1:] or [p.name for p in sorted(OUT.iterdir()) if (p / "meta.json").exists()]
    report = []
    for slug in slugs:
        meta = json.loads((OUT / slug / "meta.json").read_text())
        if meta["final_url"].startswith("chrome-error"):
            print(f"{slug}: skipped (page did not load: {meta.get('goto_error', '')[:80]})")
            report.append({"slug": slug, "skipped": meta.get("goto_error")})
            continue
        r = analyze(slug)
        report.append(r)
        print(f"\n## {slug} ({r['height']}px)")
        print("| source | ms | KB | viewport px mismatch | viewport 8x8 mismatch | viewport ink recall | full 8x8 mismatch | full ink recall | text runs | rects | borders | images |")
        print("|---|---|---|---|---|---|---|---|---|---|---|---|")
        for name, s in r["sources"].items():
            print(f"| {name} | {s['ms']} | {s['bytes'] // 1024} | {s['viewport']['mismatch_px_pct']} | "
                  f"{s['viewport'].get('mismatch_8x8_pct')} | {s['viewport']['ink_recall_pct']} | "
                  f"{s['full'].get('mismatch_8x8_pct')} | {s['full']['ink_recall_pct']} | "
                  f"{s.get('text_runs')} | {s['rect']} | {s['border']} | {s['image']} |")
        for name, s in r["sources"].items():
            extra = {k: v for k, v in s.items() if k not in ("viewport", "full", "ms", "bytes", "rect", "border", "image", "image_px", "text_runs", "chars")}
            print(f"  {name}: {extra}")
    (OUT / "report.json").write_text(json.dumps(report, indent=1))


if __name__ == "__main__":
    main()
