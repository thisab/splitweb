"""Milestone 0 extraction spike.

For each reference site, at an 800x600 viewport, capture:
  domsnapshot.json  DOMSnapshot.captureSnapshot (computed styles, paint order, DOM rects)
  layertree.json    LayerTree layers + snapshotCommandLog of each layer that draws content
  jswalker.json     injected engine-agnostic walker (jswalker.js)
  screenshot_viewport.png / screenshot_full.png   Page.captureScreenshot
  meta.json         timings and byte sizes

Usage: .venv/bin/python spikes/extract.py [slug ...]
"""
import base64
import json
import sys
import time
from pathlib import Path

from playwright.sync_api import sync_playwright

HERE = Path(__file__).resolve().parent
OUT = HERE / "out"

SITES = {
    "wikipedia": "https://en.wikipedia.org/wiki/Intel_80486",
    "hn": "https://news.ycombinator.com",
    "github": "https://github.com/torvalds/linux",
    "g1": "https://g1.globo.com",
    "discourse": "https://meta.discourse.org",
}

# Same property list as the JS walker, so the two are directly comparable.
STYLE_PROPS = [
    "display", "visibility", "position", "z-index", "opacity", "transform",
    "filter", "box-shadow", "overflow-x", "overflow-y",
    "color", "background-color", "background-image",
    "border-top-width", "border-right-width", "border-bottom-width", "border-left-width",
    "border-top-style", "border-right-style", "border-bottom-style", "border-left-style",
    "border-top-color", "border-right-color", "border-bottom-color", "border-left-color",
    "font-family", "font-size", "font-weight", "font-style", "text-decoration-line",
    "text-transform", "clip-path",
]


def dump(path: Path, obj) -> int:
    data = json.dumps(obj, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    path.write_bytes(data)
    return len(data)


def timed(fn):
    t = time.perf_counter()
    r = fn()
    return r, round((time.perf_counter() - t) * 1000, 1)


def capture(p, slug: str, url: str) -> dict:
    d = OUT / slug
    d.mkdir(parents=True, exist_ok=True)
    browser = p.chromium.launch()
    # Present the regular Chrome UA of the bundled Chromium (D-007): the bundled
    # UA with the "HeadlessChrome" token replaced by "Chrome".
    probe = browser.new_page()
    ua = probe.evaluate("navigator.userAgent").replace("HeadlessChrome/", "Chrome/")
    probe.close()
    page = browser.new_page(viewport={"width": 800, "height": 600}, user_agent=ua)
    cdp = page.context.new_cdp_session(page)
    meta = {"slug": slug, "url": url, "chromium": browser.version, "user_agent": ua}

    layers_box = {"layers": [], "events": 0}

    def on_layers(ev):
        layers_box["events"] += 1
        if ev.get("layers") is not None:
            layers_box["layers"] = ev["layers"]

    cdp.on("LayerTree.layerTreeDidChange", on_layers)

    t = time.perf_counter()
    try:
        page.goto(url, wait_until="load", timeout=60000)
    except Exception as ex:  # keep going with whatever loaded
        meta["goto_error"] = str(ex)[:300]
    try:
        page.wait_for_load_state("networkidle", timeout=10000)
    except Exception:
        meta["networkidle"] = False
    page.wait_for_timeout(1500)
    # LayerTree.enable does not emit the current tree; layerTreeDidChange only
    # fires on the next compositor change. Enable after load, then nudge the
    # scroll position by 1px and back to force one.
    cdp.send("LayerTree.enable")
    page.evaluate("window.scrollTo(0, 1); window.scrollTo(0, 0)")
    for _ in range(40):
        if layers_box["layers"]:
            break
        page.wait_for_timeout(50)
    meta["load_ms"] = round((time.perf_counter() - t) * 1000)
    meta["final_url"] = page.url
    meta["title"] = page.title()

    # 1. viewport screenshot (reference for what the user sees first)
    shot, ms = timed(lambda: cdp.send("Page.captureScreenshot", {"format": "png"}))
    (d / "screenshot_viewport.png").write_bytes(base64.b64decode(shot["data"]))
    meta["screenshot_viewport_ms"] = ms

    # 2. DOMSnapshot
    snap, ms = timed(lambda: cdp.send("DOMSnapshot.captureSnapshot", {
        "computedStyles": STYLE_PROPS,
        "includePaintOrder": True,
        "includeDOMRects": True,
    }))
    meta["domsnapshot"] = {"ms": ms, "bytes": dump(d / "domsnapshot.json", snap),
                           "documents": len(snap["documents"]),
                           "layout_nodes": sum(len(x["layout"]["nodeIndex"]) for x in snap["documents"]),
                           "text_boxes": sum(len(x["textBoxes"]["layoutIndex"]) for x in snap["documents"])}
    del snap

    # 3. LayerTree: snapshot every layer that draws content
    def layertree():
        out = []
        for layer in layers_box["layers"]:
            entry = {"layer": layer}
            if layer.get("drawsContent"):
                try:
                    sid = cdp.send("LayerTree.makeSnapshot", {"layerId": layer["layerId"]})["snapshotId"]
                    entry["commandLog"] = cdp.send("LayerTree.snapshotCommandLog", {"snapshotId": sid})["commandLog"]
                    cdp.send("LayerTree.releaseSnapshot", {"snapshotId": sid})
                except Exception as ex:
                    entry["error"] = str(ex)[:300]
            out.append(entry)
        return out

    lt, ms = timed(layertree)
    meta["layertree"] = {"ms": ms, "bytes": dump(d / "layertree.json", {"layers": lt}),
                         "layers": len(lt), "events": layers_box["events"],
                         "commands": sum(len(e.get("commandLog", [])) for e in lt),
                         "errors": sum(1 for e in lt if "error" in e)}
    del lt

    # 4. JS walker
    # Return a JSON string: Playwright's structured serialization of a large
    # object costs ~5x the walk itself (1262 ms vs 248 ms on Wikipedia).
    js = "() => JSON.stringify((" + (HERE / "jswalker.js").read_text() + ")())"
    walk, ms = timed(lambda: json.loads(page.evaluate(js)))
    meta["jswalker"] = {"ms": ms, "in_page_ms": walk["inPageMs"],
                        "bytes": dump(d / "jswalker.json", walk),
                        "elements": len(walk["elements"]), "texts": len(walk["texts"]),
                        "chars_measured": walk["charsMeasured"], "pseudo_missed": walk["pseudo"]}
    del walk

    # 5. full-page screenshot last: captureBeyondViewport may trigger relayout
    lm = cdp.send("Page.getLayoutMetrics")
    cs = lm["cssContentSize"]
    meta["content_size"] = [cs["width"], cs["height"]]
    h = min(cs["height"], 16384)
    shot, ms = timed(lambda: cdp.send("Page.captureScreenshot", {
        "format": "png", "captureBeyondViewport": True,
        "clip": {"x": 0, "y": 0, "width": 800, "height": h, "scale": 1}}))
    (d / "screenshot_full.png").write_bytes(base64.b64decode(shot["data"]))
    meta["screenshot_full_ms"] = ms

    dump(d / "meta.json", meta)
    browser.close()
    return meta


def main():
    sys.exit("disabled: this experiment opened websites with Playwright's pinned browser, which now opens "
             "local test pages only (D-235)")
    slugs = sys.argv[1:] or list(SITES)
    OUT.mkdir(exist_ok=True)
    dump(OUT / "_props.json", STYLE_PROPS)  # order of DOMSnapshot layout.styles entries
    with sync_playwright() as p:
        for slug in slugs:
            try:
                m = capture(p, slug, SITES[slug])
                print(json.dumps({k: m[k] for k in ("slug", "final_url", "load_ms", "domsnapshot", "layertree", "jswalker") if k in m}))
            except Exception as ex:
                print(f"{slug}: FAILED {ex}", file=sys.stderr)


if __name__ == "__main__":
    main()
