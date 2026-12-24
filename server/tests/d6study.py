"""D6 study: what the image path does with real pages, per session format and memory profile.

Usage (from server/, needs the Chromium sandbox prerequisite of docs/RUNNING.md; run it inside
`systemd-run --user --scope -p MemoryMax=2G -p MemorySwapMax=0`, one page at a time):
  ../.venv/bin/python tests/d6study.py OUTDIR URL [URL ...] [--width 1024 --height 700]
      [--formats rgb555,pal8] [--profiles ram16,ram32,ram64] [--save-crops DIR]
      [--fixtures] [--allow-test-origin 127.0.0.1:8097]

For each URL, in one sandboxed Chromium behind the network guard (as the browsing server), it
loads the page once and converts it once per (session format, memory profile): the same capture
code, candidate store and planner as a session. It writes OUTDIR/NN.json with, per conversion,
the P0 log-only data (every box with its outcome, intrinsic sizes, first-screen population,
negotiated limits, the planner's per-image records with the selection rule and colour-spread
statistics), and per distinct image a set of content features for the classification study:
distinct colours, lossless and JPEG sizes of the source, edge density, element kind.

Nothing here changes a decision. The pages are public and unauthenticated. With --save-crops
the captured pixels are written (PNG) for the local resizing study: third-party images, to be
kept local and untracked, never committed or published.
"""
import argparse
import hashlib
import json
import os
import sys
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), "refclient"))
sys.path.insert(0, HERE)

MIB = 1 << 20
# Session limits per RAM class: IMAGES.md section 4.7 (A, R, max_decoded in MiB; max_encoded
# A - R). The 64 MiB figures are the design table's; the production client's own are logged by
# its sessions.
PROFILES = {"ram16": (2.04, 0.34, 1.91), "ram32": (8.17, 1.36, 7.66), "ram64": (13.45, 2.24, 12.61)}
FORMATS = {"rgb555": 2, "pal8": 3}      # swcore PIXEL format ids, resolved below


def limits_for(name):
    from swcore import imgplan as G
    a, r, d = (int(v * MIB) for v in PROFILES[name])
    return G.Limits(1024, a, r, a - r, d)


def features(img, kind):
    """Classification features of one captured crop (study only; not a production decision)."""
    import numpy as np
    from PIL import Image
    from swcore import imgenc as E
    a = np.asarray(img)
    h, w, _ = a.shape
    px = h * w
    packed = (a[..., 0].astype(np.uint32) << 16) | (a[..., 1].astype(np.uint32) << 8) | a[..., 2]
    vals, counts = np.unique(packed, return_counts=True)
    top16 = float(np.sort(counts)[-16:].sum()) / px
    luma = 0.299 * a[..., 0] + 0.587 * a[..., 1] + 0.114 * a[..., 2]
    gx = np.abs(np.diff(luma, axis=1)).mean() if w > 1 else 0.0
    gy = np.abs(np.diff(luma, axis=0)).mean() if h > 1 else 0.0
    # fraction of horizontally adjacent pixel pairs that are exactly equal: flat areas
    same = float((packed[:, 1:] == packed[:, :-1]).mean()) if w > 1 else 1.0
    lossless = len(zlib.compress(a.astype(np.uint8).tobytes(), 6))
    q = 75
    jb = E.encode_jpeg(Image.fromarray(a), q, "4:2:0", grey=E.achromatic(img))
    return {"kind": kind, "w": w, "h": h, "px": px, "colours": int(len(vals)), "top16": round(top16, 4),
            "edge": round(float(gx + gy) / 2, 3), "same_h": round(same, 4),
            "rgb888_zlib": lossless, "jpeg_q75": len(jb),
            "ratio_l_j": round(lossless / max(1, len(jb)), 2)}


def run_page(b, url, a, fonts, out_dir, idx, crops_dir):
    from playwright.sync_api import TimeoutError as PlaywrightTimeout
    from browsing.convert import Converter, capture
    from browsing.worker import SETTLE_MAX_MS
    from browsing import bitmaps as BM
    from swcore import imgenc as E, imgplan as G, imgsrc as S
    from splitweb.palette import standin_palette
    from render import CLIENT_FACES
    pal = tuple(tuple(c) for c in standin_palette())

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
    rec["viewport"] = dict(b.page.viewport_size)
    cap, tm = capture(b.page, b.cdp, natural=True)
    rec["natural_elements"] = len(cap["natural"])
    feats = {}
    saved = {}

    # feature capture: wrap the store so every distinct crop is described once (study only)
    orig_pixel = S.CandidateStore.pixel

    def pixel(self, ckey, img):
        short = ckey[3][:12]
        if short not in feats:
            feats[short] = features(img, None)
            if crops_dir and img.width >= 64 and img.height >= 64 and len(saved) < a.max_crops:
                path = os.path.join(crops_dir, f"{idx:02d}-{short}.png")
                img.save(path, compress_level=1)
                saved[short] = os.path.basename(path)
        return orig_pixel(self, ckey, img)

    S.CandidateStore.pixel = pixel
    rec["runs"] = []
    try:
        for fname in a.formats.split(","):
            fmt = E.P.PAL8 if fname == "pal8" else E.P.RGB555
            policy = E.Policy(fmt, palette=pal if fmt == E.P.PAL8 else (), deflate=True, jpeg=True)
            for pname in a.profiles.split(","):
                limits = limits_for(pname)
                t1 = time.monotonic()
                conv = Converter(fonts, CLIENT_FACES, policy, limits)
                conv.prepare(cap, page=b.page, cdp=b.cdp)
                page, st = conv.to_page(cap, cap["url"])
                ms = int((time.monotonic() - t1) * 1000)
                planner = G.Planner(limits)
                ins = list(page.images.values())
                plan = planner.document(1, ins)
                records = []
                for r in plan.records:
                    r = dict(r)
                    key = r.pop("key", None)
                    r["key"] = key[3][:12] if isinstance(key, tuple) and len(key) == 4 else None
                    records.append(r)
                ph = {}
                for what in plan.decisions.values():
                    if what[0] == "placeholder":
                        n = G.REASONS[what[1]]
                        ph[n] = ph.get(n, 0) + 1
                keep = {k: st[k] for k in ("bitmaps", "bitmap_kinds", "bitmap_reused", "not_captured",
                                           "capture_failed", "bitmap_bytes", "boxes", "boxes_dropped",
                                           "vp_images", "vp_px", "box_px", "capture_limits",
                                           "captures", "captured_px") if k in st}
                rec["runs"].append({"format": fname, "profile": pname, "convert_ms": ms,
                                    "limits": {"image_budget": limits.image_budget,
                                               "decode_reserve": limits.decode_reserve,
                                               "max_encoded": limits.max_encoded,
                                               "max_decoded": limits.max_decoded},
                                    "stats": keep, "records": records, "placeholders": ph,
                                    "used": planner.used()})
    finally:
        S.CandidateStore.pixel = orig_pixel
    # element kind per content key, from the first run's boxes
    kinds = {}
    for run in rec["runs"]:
        for bx in run["stats"].get("boxes", ()):
            if bx.get("key"):
                kinds.setdefault(bx["key"], bx["kind"])
    for k, f in feats.items():
        f["kind"] = kinds.get(k)
    rec["features"] = feats
    rec["crops"] = saved
    with open(os.path.join(out_dir, f"{idx:02d}.json"), "w") as fh:
        json.dump(rec, fh)
    n = sum(len(r["records"]) for r in rec["runs"])
    print(f"{idx:02d} {url}: {len(feats)} distinct images, {n} records, "
          f"{len(saved)} crops saved, {rec['load_ms']} ms load", flush=True)


def parse_origin(s):
    host, _, port = s.rpartition(":")
    return host.strip("[]"), int(port)


def main():
    import ownhome
    ownhome.enter()
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("out")
    ap.add_argument("urls", nargs="*")
    ap.add_argument("--width", type=int, default=1024)
    ap.add_argument("--height", type=int, default=700)
    ap.add_argument("--formats", default="rgb555,pal8")
    ap.add_argument("--profiles", default="ram16,ram32,ram64")
    ap.add_argument("--save-crops", default=None, metavar="DIR")
    ap.add_argument("--first-index", type=int, default=1, help="number of the first URL (file name)")
    ap.add_argument("--max-crops", type=int, default=40, help="crops saved per page")
    ap.add_argument("--fixtures", action="store_true",
                    help="serve server/tests/pages on 127.0.0.1 and list its address")
    ap.add_argument("--allow-test-origin", type=parse_origin, action="append", default=[])
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    if a.save_crops:
        os.makedirs(a.save_crops, exist_ok=True)
    origins = list(a.allow_test_origin)
    base = None
    if a.fixtures:
        import pagesrv
        web = pagesrv.start()
        origins.append(("127.0.0.1", web.server_address[1]))
        base = f"http://127.0.0.1:{web.server_address[1]}/"
        print(f"fixtures: {base} (a URL 'fixture:NAME' is NAME there)", flush=True)
    from browsing.chromium import Browser
    from browsing.fonts import Fonts
    from browsing.netguard import Policy
    fonts = Fonts()
    b = Browser(Policy(origins), a.width, a.height)
    try:
        for i, url in enumerate(a.urls, a.first_index):
            if base and url.startswith("fixture:"):
                url = base + url[len("fixture:"):]
            try:
                run_page(b, url, a, fonts, a.out, i, a.save_crops)
            except Exception as e:                      # one page never stops the study
                print(f"{i:02d} {url}: FAILED {type(e).__name__}: {e}", flush=True)
    finally:
        b.close() if hasattr(b, "close") else None


if __name__ == "__main__":
    main()
