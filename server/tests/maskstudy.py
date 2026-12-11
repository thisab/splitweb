"""Cost study of compact bitmap representations (checkpoint 3.3, PHASE3_PLAN.md 4).

Investigation only: none of these formats exists in the protocol. For the bitmaps the
converter makes from stored captures (compare.py --save-capture), it estimates what
each representation would cost:

- rgb555: the current images (PROTOCOL.md 4.3: rows padded to 32 bits, image_cost
  64 + stride * h);
- mask1, mask2, mask4: a coverage mask of 1, 2 or 4 bits per pixel plus one colour,
  for bitmaps that are two-coloured (a foreground over a flat background): the client
  would draw the colour through the mask;
- glyphs: two-coloured bitmaps cut at empty columns into pieces (glyphs or groups of
  touching glyphs), each distinct piece a 2-bpp mask held once, drawn as often as it
  appears on the page;
- whole: each two-coloured bitmap as one 2-bpp mask (the expression as a unit).

For each: wire bytes (raw and zlib-compressed, as a compressed transport would carry
them), client storage (image_cost with the mask's stride), resource metadata (frame
headers per image), objects drawn, and fidelity (error of the reconstructed colours
against Chromium's pixels, compared with RGB555's own quantization error).

Run from server/: ../.venv/bin/python tests/maskstudy.py CAPTURE.pkl... [--json]
"""
import hashlib
import json
import os
import pickle
import sys
import zlib

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

TWO_TONE_RESIDUAL = 24      # 95th percentile distance (0-255 units) from the bg-fg line
EMPTY = 12                  # max distance from the background of an empty column


def stride(w, bpp):
    return (w * bpp + 31) // 32 * 4


def overheads():
    """(bytes of the frames that define one image beyond its pixels, bytes of one
    DRAW_IMAGE object frame, its document_cost), from the server's encoder."""
    from types import SimpleNamespace
    from swcore.session import P, Page
    from compare import protocol_bytes
    from PIL import Image
    from swcore import imgenc as E, imgplan as G
    a = SimpleNamespace(image_budget=3 << 20, decode_reserve=1 << 20, format=2, width=640)
    raw = E.pixel_candidate(Image.new("RGB", (8, 8)), E.Policy(2))     # RAW only

    def page(n_img, n_draw):
        imgs = {("i", k): G.ImageIn(("i", k), raw) for k in range(n_img)}
        objs = [{"op": P.DRAW_IMAGE, "image_id": ("i", k % max(n_img, 1)), "dest": (0, 0, 512, 512),
                 "clip": None, "header_flags": 0, "parent_id": 0, "object_id": k + 1, "paint_order": k}
                for k in range(n_draw)]
        pg = Page("http://x.test/", b"t", 64 * 64, 64 * 64, (255, 255, 255), {}, imgs, objs)
        pg.links = {}
        return protocol_bytes(pg, a)
    p0, p1, p2 = page(0, 0), page(1, 1), page(1, 2)
    draw = p2["bytes"] - p1["bytes"]
    meta = p1["image_bytes"] - stride(8, 16) * 8
    return meta, draw, p2["document_cost"] - p1["document_cost"]


def two_tone(px):
    """(bg, fg, t) if the RGB pixels (h, w, 3) are a foreground over a flat background:
    bg the most common border colour, fg the pixel farthest from it, t each pixel's
    position on the line from bg to fg (0..1); else None.

    Chromium draws text with subpixel (LCD) antialiasing: glyph edges have colour
    fringes. The test runs on the pixels averaged over 3 horizontal neighbours, which
    removes such fringes; the fringes a mask cannot keep count in its error, measured
    against the original pixels."""
    orig = px.astype(float)
    pad = np.pad(orig, ((0, 0), (1, 1), (0, 0)), mode="edge")
    px = (pad[:, :-2] + pad[:, 1:-1] + pad[:, 2:]) / 3
    border = np.concatenate([px[0], px[-1], px[:, 0], px[:, -1]]).reshape(-1, 3)
    vals, counts = np.unique(np.round(border), axis=0, return_counts=True)
    bg = vals[counts.argmax()]
    d = px.reshape(-1, 3) - bg
    dist = np.sqrt((d * d).sum(1))
    if dist.max() < EMPTY:
        return None                                 # flat: a RECT, not a mask
    fg = px.reshape(-1, 3)[dist.argmax()]
    v = fg - bg
    t = np.clip(d @ v / (v @ v), 0, 1)
    resid = np.sqrt(((d - np.outer(t, v)) ** 2).sum(1))
    if np.percentile(resid, 95) > TWO_TONE_RESIDUAL:
        return None
    # the coverage itself from the original pixels, between the original extremes
    d = orig.reshape(-1, 3) - bg
    fg = orig.reshape(-1, 3)[np.sqrt((d * d).sum(1)).argmax()]
    v = fg - bg
    t = np.clip(d @ v / (v @ v), 0, 1)
    return bg, fg, t.reshape(px.shape[:2])


def quant(t, bits):
    levels = (1 << bits) - 1
    return np.round(t * levels).astype(np.uint8), levels


def pack(q, bits):
    """Rows of q (values < 2**bits), most significant bits first, padded to 32 bits."""
    h, w = q.shape
    s, per = stride(w, bits), 8 // bits
    full = np.zeros((h, s * per), dtype=np.uint8)
    full[:, :w] = q
    shifts = np.array([8 - bits * (k + 1) for k in range(per)], dtype=np.uint8)
    return (full.reshape(h, s, per) << shifts).sum(axis=2, dtype=np.uint16).astype(np.uint8).tobytes()


def pack555(px):
    h, w, _ = px.shape
    v = ((px[:, :, 0].astype(np.uint16) >> 3) << 10) | ((px[:, :, 1].astype(np.uint16) >> 3) << 5) \
        | (px[:, :, 2].astype(np.uint16) >> 3)
    full = np.zeros((h, stride(w, 16) // 2), dtype="<u2")
    full[:, :w] = v
    return full.tobytes()


def error(px, rec):
    e = np.abs(px.astype(float) - rec).max(axis=2)
    return float(e.mean()), float((e > 48).mean())


def rgb555(px):
    q = (px.astype(np.uint16) >> 3) << 3
    return q | (q >> 5)


def pieces(t):
    """[(x0, x1)] column ranges between empty columns of coverage t."""
    ink = (t > EMPTY / 255).any(axis=0)
    out, x = [], 0
    w = len(ink)
    while x < w:
        if not ink[x]:
            x += 1
            continue
        x1 = x
        while x1 < w and ink[x1]:
            x1 += 1
        out.append((x, x1))
        x = x1
    return out


def study(cap, meta, draw_bytes, draw_cost):
    from browsing.convert import Converter
    from browsing.fonts import Fonts
    from render import CLIENT_FACES
    from swcore.session import P
    from swcore import imgenc as E
    conv = Converter(Fonts(), CLIENT_FACES, E.Policy(4))    # RGB888: the original pixels
    conv.prepare(dict(cap))
    page, st = conv.to_page(dict(cap), cap["url"])
    draws = {}
    for o in page.objects:
        if o["op"] == P.DRAW_IMAGE:
            draws[o["image_id"]] = draws.get(o["image_id"], 0) + 1
    res = {"url": cap["url"], "page_px": page.w // 64 * page.h // 64, "kinds": {}}
    glyphs = {}             # piece hash -> (w, h) for 2-bpp masks held once
    for lid, im in conv.images.items():
        if im.candidate is None:
            continue
        w, h, data = im.candidate.width, im.candidate.height, im.candidate.data(E.RAW)
        kind = conv.image_kinds.get(lid, "?")
        k = res["kinds"].setdefault(kind, {"images": 0, "draws": 0, "px": 0, "rgb555": 0, "rgb555_z": 0,
                                           "rgb555_err": 0.0, "two_tone": 0, "two_tone_px": 0,
                                           **{f"mask{b}{s}": 0 for b in (1, 2, 4) for s in ("", "_z")},
                                           **{f"mask{b}_err": 0.0 for b in (1, 2, 4)},
                                           **{f"mask{b}_bad": 0.0 for b in (1, 2, 4)},
                                           "tt_rgb555": 0, "tt_rgb555_z": 0, "tt_draws": 0,
                                           "pieces": 0, "piece_draws": 0})
        px = np.frombuffer(data, dtype=np.uint8).reshape(h, stride(w, 24))[:, :w * 3].reshape(h, w, 3)
        n = draws.get(lid, 0)
        k["images"] += 1
        k["draws"] += n
        k["px"] += w * h
        r555 = rgb555(px)
        z555 = len(zlib.compress(pack555(px), 6))
        k["rgb555"] += stride(w, 16) * h
        k["rgb555_z"] += z555
        k["rgb555_err"] += error(px, r555)[0] * w * h
        tt = two_tone(px)
        if tt is None:
            continue
        bg, fg, t = tt
        k["two_tone"] += 1
        k["two_tone_px"] += w * h
        k["tt_rgb555"] += stride(w, 16) * h
        k["tt_rgb555_z"] += z555
        k["tt_draws"] += n
        for b in (1, 2, 4):
            q, levels = quant(t, b)
            packed = pack(q, b)
            k[f"mask{b}"] += len(packed)
            k[f"mask{b}_z"] += len(zlib.compress(packed, 6))
            rec = bg + (q.astype(float) / levels)[:, :, None] * (fg - bg)
            e, bad = error(px, rec)
            k[f"mask{b}_err"] += e * w * h
            k[f"mask{b}_bad"] += bad * w * h
        for x0, x1 in pieces(t):
            col = t[:, x0:x1]
            rows = np.where((col > EMPTY / 255).any(axis=1))[0]
            q, _ = quant(col[rows[0]:rows[-1] + 1], 2)
            key = hashlib.sha1(q.tobytes() + repr(q.shape).encode()).hexdigest()
            glyphs.setdefault(key, q.shape)
            k["pieces"] += 1
            k["piece_draws"] += n
    for k in res["kinds"].values():
        px_ = max(k["px"], 1)
        k["rgb555_err"] /= px_
        for b in (1, 2, 4):
            ttp = max(k["two_tone_px"], 1)
            k[f"mask{b}_err"] /= ttp
            k[f"mask{b}_bad"] /= ttp
    res["unique_pieces"] = len(glyphs)
    res["unique_piece_bytes"] = sum(stride(w, 2) * h for h, w in glyphs.values())
    res["overheads"] = {"image_meta": meta, "draw_bytes": draw_bytes, "draw_cost": draw_cost}
    res["bitmap_area_share"] = sum(k["px"] * 1.0 for k in res["kinds"].values()) / max(res["page_px"], 1)
    return res


def summary(r):
    """Per page: the representations compared, for all two-coloured bitmaps."""
    meta, draw = r["overheads"]["image_meta"], r["overheads"]["draw_bytes"]
    ks = r["kinds"].values()
    tot = lambda f: sum(k[f] for k in ks)
    n_tt, draws_tt = tot("two_tone"), tot("tt_draws")
    rows = {
        "rgb555 (two-tone ones)": (tot("tt_rgb555") + n_tt * meta + draws_tt * draw, tot("tt_rgb555_z"),
                                   tot("tt_rgb555") + 64 * n_tt, n_tt, draws_tt),
    }
    for b in (1, 2, 4):
        rows[f"mask {b}-bpp whole"] = (tot(f"mask{b}") + n_tt * (meta + 4) + draws_tt * draw,
                                       tot(f"mask{b}_z"), tot(f"mask{b}") + 64 * n_tt, n_tt, draws_tt)
    up, ub = r["unique_pieces"], r["unique_piece_bytes"]
    pd = tot("piece_draws")
    rows["mask 2-bpp deduplicated pieces"] = (ub + up * (meta + 4) + pd * (draw + 4), None,
                                              ub + 64 * up, up, pd)
    return rows


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    meta, draw_bytes, draw_cost = overheads()
    for path in args:
        with open(path, "rb") as f:
            cap = pickle.load(f)
        r = study(cap, meta, draw_bytes, draw_cost)
        if "--json" in sys.argv:
            print(json.dumps(r))
            continue
        print(f"\n{r['url'][:90]}\n  bitmap area {100 * r['bitmap_area_share']:.1f}% of the page;"
              f" image metadata {meta} B, DRAW_IMAGE {draw_bytes} B (document_cost {draw_cost})")
        print(f"  {'kind':8} {'imgs':>5} {'draws':>5} {'kpx':>7} {'2-tone':>6} {'rgb555':>9} {'z':>8}"
              f" {'err555':>6} {'m1 err/bad%':>12} {'m2 err/bad%':>12} {'m4 err/bad%':>12}")
        for kind, k in sorted(r["kinds"].items()):
            print(f"  {kind:8} {k['images']:5} {k['draws']:5} {k['px'] / 1000:7.1f} {k['two_tone']:6}"
                  f" {k['rgb555']:9} {k['rgb555_z']:8} {k['rgb555_err']:6.1f}"
                  + "".join(f" {k[f'mask{b}_err']:6.1f}/{100 * k[f'mask{b}_bad']:4.1f}" for b in (1, 2, 4)))
        print(f"  {'two-tone bitmaps as':34} {'wire B':>9} {'zlib px B':>9} {'client B':>9} {'res':>5} {'draws':>6}")
        for name, (wire, z, client, res, dr) in summary(r).items():
            print(f"  {name:34} {wire:9} {z if z is not None else '-':>9} {client:9} {res:5} {dr:6}")


if __name__ == "__main__":
    main()
