"""Reduces the milestone 0 extractions of the reference sites to workload profiles.

Usage: python3 extract_profiles.py [SPIKES_OUT] [-o profiles.json]

SPIKES_OUT is the git-ignored output of spikes/extract.py (default: spikes/out relative
to the repository root). The profiles hold numbers only: counts, size distributions and
image dimensions. No page text, URL or pixel is kept (D-072).

Mapping of extracted elements to 1.0 objects (a calculated estimate, not a server
extraction):
- every visible text run of the JS walker is one TEXT object (one byte per character);
- every visible box with a background colour or a border is one RECT;
- every visible img, svg, canvas or video box is one image drawn at its rendered size;
  boxes with the same image source and size are one image drawn several times;
- every visible line box of a link is one INTERACTIVE_REGION, with the length of its
  href (at most 1024);
- every visible position: fixed or sticky element is one LAYER;
- boxes with a CSS background image are listed separately (an upper bound of extra
  bitmaps: the extraction does not say which would be sent as images);
- a box with a walker clip counts as clipped (HAS_CLIP), an upper bound;
- fonts: distinct (family, size, weight, style) of the text runs, at most 64.
"""
import argparse
import json
import math
import sys
from collections import Counter
from pathlib import Path

SITES = ["wikipedia", "hn", "github", "g1", "discourse"]
ROOT = Path(__file__).resolve().parents[3]


def profile(site_dir: Path):
    d = json.loads((site_dir / "jswalker.json").read_text())
    meta = json.loads((site_dir / "meta.json").read_text())
    P = {n: i for i, n in enumerate(d["props"])}
    S = d["styles"]

    def visible(r):
        return r[2] > 0 and r[3] > 0

    runs = Counter()
    fonts = set()
    text_clipped = 0
    for t in d["texts"]:
        if t["w"] <= 0 or t["h"] <= 0 or t["x"] < 0:
            continue
        runs[len(t["adv"])] += 1
        text_clipped += bool(t.get("clip"))
        st = S[t["s"]]
        fonts.add((st[P["font-family"]], st[P["font-size"]], st[P["font-weight"]], st[P["font-style"]]))
    rects_fill = rects_border = rects_clipped = layers = 0
    hrefs = Counter()
    images, backgrounds = [], []
    groups = {}
    for e in d["elements"]:
        st = S[e["s"]]
        if st[P["display"]] == "none" or st[P["visibility"]] != "visible":
            continue
        rs = [r for r in e["rects"] if visible(r)]
        if not rs:
            continue
        clipped = bool(e.get("clip"))
        if st[P["position"]] in ("fixed", "sticky"):
            layers += 1
        bg = st[P["background-color"]] not in ("rgba(0, 0, 0, 0)", "transparent")
        bd = any(st[P[f"border-{s}-style"]] != "none" and st[P[f"border-{s}-width"]] != "0px"
                 for s in ("top", "right", "bottom", "left"))
        if bg or bd:
            for _ in rs:
                if bd:
                    rects_border += 1
                else:
                    rects_fill += 1
                rects_clipped += clipped
        if st[P["background-image"]] != "none":
            backgrounds += [[math.ceil(r[2]), math.ceil(r[3])] for r in rs]
        if e["tag"] in ("img", "svg", "canvas", "video"):
            for r in rs:
                w, h = math.ceil(r[2]), math.ceil(r[3])
                src = e.get("src")
                if src:
                    g = groups.setdefault((src, w, h), len(groups))
                else:
                    g = -1
                images.append([w, h, g])
        if e["tag"] == "a":
            n = min(1024, len(e.get("href") or ""))
            hrefs[n] += len(rs)
    return {
        "doc_height": meta["content_size"][1],
        "text_runs": {str(k): v for k, v in sorted(runs.items())},
        "text_clipped": text_clipped,
        "rects_fill": rects_fill,
        "rects_border": rects_border,
        "rects_clipped": rects_clipped,
        "regions_href": {str(k): v for k, v in sorted(hrefs.items())},
        "images": images,
        "backgrounds": backgrounds,
        "layers": layers,
        "fonts": min(64, len(fonts)),
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("spikes_out", nargs="?", default=str(ROOT / "spikes" / "out"))
    ap.add_argument("-o", "--output", default=str(Path(__file__).with_name("profiles.json")))
    a = ap.parse_args()
    src = Path(a.spikes_out)
    out = {
        "about": "Workload profiles of the five reference sites, derived from the milestone 0 "
                 "JS walker extractions (Chromium 159, 800 px viewport, 2026-12-05) by "
                 "extract_profiles.py. Numbers only; see that script for the mapping (D-072).",
        "sites": {},
    }
    for s in SITES:
        if not (src / s / "jswalker.json").exists():
            sys.exit(f"missing extraction for {s}: run spikes/extract.py first")
        out["sites"][s] = profile(src / s)
    lines = ["{", f' "about": {json.dumps(out["about"])},', ' "sites": {']
    for i, (s, p) in enumerate(out["sites"].items()):
        lines.append(f'  {json.dumps(s)}: {{')
        items = [f'   {json.dumps(k)}: {json.dumps(v, separators=(",", ":"))}' for k, v in p.items()]
        lines.append(",\n".join(items))
        lines.append("  }" + ("," if i < len(out["sites"]) - 1 else ""))
    lines += [" }", "}"]
    Path(a.output).write_text("\n".join(lines) + "\n")
    for s, p in out["sites"].items():
        print(f"{s}: runs {sum(p['text_runs'].values())}, rects {p['rects_fill'] + p['rects_border']}, "
              f"regions {sum(p['regions_href'].values())}, images {len(p['images'])}, "
              f"layers {p['layers']}, fonts {p['fonts']}")


if __name__ == "__main__":
    main()
