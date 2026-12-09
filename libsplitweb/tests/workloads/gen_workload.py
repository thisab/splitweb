"""Generates 1.0 server-to-client streams from workload profiles (D-072).

Usage:
  python3 gen_workload.py -o OUT.bin --sequence wikipedia,g1 [--format rgb555]
         [--max-message N] [--image-budget N] [--document-budget N] [--palette N]
         [--backgrounds] [--no-adapt] [--summary]

Each name in the sequence is one document: a reference-site profile from profiles.json,
or a synthetic workload (SYNTHETIC below). The stream starts with the server preamble and
a HELLO_ACK, then one document per name, in order.

Text and pixels are synthetic: only the dimensions come from the profiles. Objects are
placed for counts, sizes and cost, not for appearance: the k-th object of a kind sits at
y = k * doc_height / count, and at an x that grows by one pixel per object id, in fonts of
11 to 21 px. Where the profile has many text runs (wikipedia: 2 122 runs in 14 682 rows,
one every 6.9 rows), the runs pile up in an overlapping diagonal column when drawn. That
is the stream, drawn as sent, not a rendering defect; for visual checks the Win32 client
has a synthetic page fixture (client-win32/tests/gen_scenes.py). By default
the generator behaves as a server that adapts to the client's limits: it truncates a
document whose cost exceeds document_budget by cutting it at a height (TRUNCATED flag),
frees cached images it no longer needs before registering more, omits an image that
cannot fit the cache, and splits IMAGE_DATA to fit max_message. With --no-adapt it does
none of that (except splitting), as a server that ignores the limits would, so the
client's overflow answers can be tested. --summary prints one JSON line per document on
standard output: calculated values for the stream, not measurements of a client.
"""
import argparse
import json
import sys
from collections import OrderedDict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "refclient"))
from splitweb import protocol as P  # noqa: E402

FORMATS = {"pal8": (1, 8), "rgb555": (2, 16), "rgb565": (3, 16), "rgb888": (4, 24)}

# Synthetic workloads, for boundaries and stress (not reference-site data).
SYNTHETIC = {
    # many small images: image table capacity
    "syn-many-images": {"doc_height": 4000, "text_runs": {"8": 50}, "rects_fill": 10,
                        "images": [[16, 16, -1]] * 1500},
    # one image larger than the small profiles' caches
    "syn-large-image": {"doc_height": 1000, "text_runs": {"10": 10},
                        "images": [[1024, 768, -1]]},
    # thousands of layers, each with one child
    "syn-many-layers": {"doc_height": 2000, "layers": 3000},
    # long text runs (wide records)
    "syn-long-text": {"doc_height": 2000, "text_runs": {"2000": 40}},
}
for k, n in (("syn-big-doc", 6),):
    SYNTHETIC[k] = {"scale": n, "base": "wikipedia"}


def load_profiles():
    return json.loads((Path(__file__).with_name("profiles.json")).read_text())["sites"]


def stride(w, bpp):
    return (w * bpp + 31) // 32 * 4


class Gen:
    def __init__(self, a):
        self.a = a
        self.fmt, self.bpp = FORMATS[a.format]
        self.out = bytearray()
        self.revision = 0
        self.fonts_defined = 0
        self.cache = OrderedDict()   # key -> (image_id, cost)
        self.used = 0
        self.next_image = 1
        self.chunk = min(a.max_message - 14, 32768)
        self.base_cache = {}

    def frame(self, msg):
        self.out += P.encode_frame(msg)

    def hdr(self, oid, order, parent=0):
        return {"object_id": oid, "parent_id": parent, "paint_order": order,
                "header_flags": 0, "clip": None}

    def clip_hdr(self, h, clipped, y):
        if clipped:
            h["header_flags"] = 1
            h["clip"] = (0, y * 64, 800 * 64, 4000 * 64)
        return h

    def pixels(self, w, h):
        pal = self.a.palette
        bpr = w * self.bpp // 8
        pad = stride(w, self.bpp) - bpr
        key = (self.fmt, w)
        if key not in self.base_cache:
            if self.fmt == 1:
                base = bytes(i % pal for i in range(w + pal))
                step = 1
            elif self.fmt in (2, 3):
                words = [(i * 37) & (0x7FFF if self.fmt == 2 else 0xFFFF) for i in range(w + 256)]
                base = b"".join(x.to_bytes(2, "little") for x in words)
                step = 2
            else:
                base = bytes((i * 11) & 0xFF for i in range(3 * (w + 256)))
                step = 3
            self.base_cache[key] = (base, step, pal if self.fmt == 1 else 256)
        base, step, period = self.base_cache[key]
        rows = []
        for y in range(h):
            o = (y % period) * step
            rows.append(base[o:o + bpr] + bytes(pad))
        return b"".join(rows)

    def build_objects(self, prof, doc_h):
        """Objects as (y, cost, kind, data), before truncation."""
        objs = []
        runs = []
        for n, c in prof.get("text_runs", {}).items():
            runs += [int(n)] * c
        rects = [False] * prof.get("rects_fill", 0) + [True] * prof.get("rects_border", 0)
        hrefs = []
        for n, c in prof.get("regions_href", {}).items():
            hrefs += [int(n)] * c
        images = prof.get("images", [])
        if self.a.backgrounds:
            images = images + [[w, h, -1] for w, h in prof.get("backgrounds", [])]

        def ys(n):
            return [(k * doc_h) // max(1, n) for k in range(n)]
        for k, (y, bd) in enumerate(zip(ys(len(rects)), rects)):
            objs.append((y, 32, "rect", (bd, k < prof.get("rects_clipped", 0))))
        for k, (y, im) in enumerate(zip(ys(len(images)), images)):
            objs.append((y, 32, "image", (k, im)))
        for k, (y, n) in enumerate(zip(ys(len(runs)), runs)):
            objs.append((y, 32 + 5 * n, "text", (n, k < prof.get("text_clipped", 0))))
        for y, n in zip(ys(len(hrefs)), hrefs):
            objs.append((y, 32 + n, "region", n))
        for k in range(prof.get("layers", 0)):
            objs.append((0, 64, "layer", k))   # LAYER plus one child RECT
        return objs

    def document(self, name, profiles):
        a = self.a
        prof = profiles.get(name) or SYNTHETIC.get(name)
        if prof is None:
            raise SystemExit(f"unknown workload {name}")
        if "scale" in prof:
            base = profiles[prof["base"]]
            s = prof["scale"]
            prof = dict(base)
            prof["doc_height"] = base["doc_height"] * s
            for k in ("text_runs", "regions_href"):
                prof[k] = {n: c * s for n, c in base[k].items()}
            for k in ("rects_fill", "rects_border", "text_clipped", "rects_clipped"):
                prof[k] = base[k] * s
            prof["images"] = base["images"] * s
        doc_h = prof["doc_height"]
        objs = self.build_objects(prof, doc_h)
        cost = sum(o[1] for o in objs)
        flags = 0
        if a.document_budget and cost > a.document_budget and not a.no_adapt:
            objs.sort(key=lambda o: o[0])
            total, keep = 0, []
            for o in objs:
                if total + o[1] > a.document_budget:
                    doc_h = o[0]
                    break
                total += o[1]
                keep.append(o)
            objs, cost, flags = keep, total, 2
        order = {"rect": 0, "layer": 1, "image": 2, "text": 3, "region": 4}
        objs.sort(key=lambda o: (order[o[2]], o[0]))

        # images needed by the document
        need = OrderedDict()
        for o in objs:
            if o[2] == "image":
                k, (w, h, g) = o[3]
                key = (name, g) if g >= 0 else (name, "u", k)
                need.setdefault(key, (w, h))
        self.revision += 1
        stats = {"name": name, "revision": self.revision, "registered": 0, "image_bytes": 0,
                 "freed": 0, "omitted": 0, "truncated": bool(flags & 2)}
        start = len(self.out)
        nfonts = max(1, prof.get("fonts", 4))
        title = name.encode()
        url = f"http://example.invalid/{name}".encode()
        # final cost after omissions is computed below; collect frames first
        body = []
        ids = {}
        for key, (w, h) in need.items():
            if key in self.cache:
                self.cache.move_to_end(key)
                ids[key] = self.cache[key][0]
                continue
            data_size = stride(w, self.bpp) * h
            icost = 64 + data_size
            if not a.no_adapt:
                if icost > a.image_budget:
                    stats["omitted"] += 1
                    continue
                for old in list(self.cache):
                    if self.used + icost <= a.image_budget:
                        break
                    if old in need:
                        continue
                    oid, oc = self.cache.pop(old)
                    self.used -= oc
                    body.append({"op": P.FREE_IMAGE, "image_id": oid})
                    stats["freed"] += 1
                if self.used + icost > a.image_budget:
                    stats["omitted"] += 1
                    continue
            iid = self.next_image
            self.next_image += 1
            self.cache[key] = (iid, icost)
            self.used += icost
            ids[key] = iid
            body.append({"op": P.REGISTER_IMAGE, "image_id": iid, "width": w, "height": h,
                         "format": self.fmt, "codec": 0, "decoded_size": data_size,
                         "encoded_size": data_size})
            data = self.pixels(w, h)
            for off in range(0, len(data), self.chunk):
                body.append({"op": P.IMAGE_DATA, "image_id": iid, "offset": off,
                             "data": data[off:off + self.chunk]})
            stats["registered"] += 1
            stats["image_bytes"] += data_size
        fonts = []
        while self.fonts_defined < min(64, nfonts):
            self.fonts_defined += 1
            f = self.fonts_defined
            fonts.append({"op": P.DEFINE_FONT, "font_id": f, "face_id": 1,
                          "size": (10 + f % 12) * 64, "strike": 0, "decoration": 0})
        objects = []
        oid = 0
        for y, c, kind, d in objs:
            if kind == "image":
                k, (w, h, g) = d
                key = (name, g) if g >= 0 else (name, "u", k)
                if key not in ids:
                    continue
            oid += 1
            hd = self.hdr(oid, len(objects))
            if kind == "rect":
                bd, clipped = d
                b = (64 * 64, 1) if bd else (0, 0)
                objects.append({"op": P.RECT, **self.clip_hdr(hd, clipped, y),
                                "bounds": ((oid % 600) * 64, y * 64, 120 * 64, 20 * 64),
                                "flags": 1, "fill": (200, 200, 220),
                                "borders": [(b[0] // 64, b[1], (0, 0, 0))] * 4})
            elif kind == "image":
                objects.append({"op": P.DRAW_IMAGE, **hd, "image_id": ids[key],
                                "dest": ((oid % 500) * 64, y * 64, w * 64, h * 64)})
            elif kind == "text":
                n, clipped = d
                text = bytes(0x61 + (i * 7 + oid) % 26 for i in range(n))
                objects.append({"op": P.TEXT, **self.clip_hdr(hd, clipped, y),
                                "font_id": 1 + oid % min(64, nfonts), "color": (0, 0, 0),
                                "x": (oid % 400) * 64, "baseline": (y + 14) * 64, "flags": 0,
                                "char_count": n, "text": text, "advances": [7 * 64 + (i % 3) * 16 for i in range(n)]})
            elif kind == "region":
                objects.append({"op": P.INTERACTIVE_REGION, **hd,
                                "bounds": ((oid % 600) * 64, y * 64, 80 * 64, 18 * 64),
                                "kind": 1, "action": 1, "flags": 0, "target_node": oid,
                                "href": b"/" + bytes(0x61 + i % 26 for i in range(max(0, d - 1)))[:max(0, d - 1)]
                                if d else b""})
            else:
                objects.append({"op": P.LAYER, **hd, "bounds": (0, 0, 800 * 64, 40 * 64),
                                "mode": 1, "sticky_top": 0, "limit_bottom": 0})
                layer_id = oid
                oid += 1
                objects.append({"op": P.RECT, **self.hdr(oid, len(objects), layer_id),
                                "bounds": (0, 0, 800 * 64, 40 * 64), "flags": 1,
                                "fill": (240, 240, 240), "borders": [(0, 0, (0, 0, 0))] * 4})
        cost = sum(P.document_cost(o) for o in objects)
        self.frame({"op": P.BEGIN_DOCUMENT, "revision": self.revision, "width": 800 * 64,
                    "height": doc_h * 64, "background": (255, 255, 255), "flags": flags,
                    "cost": cost, "url": url, "title": title})
        for m in fonts + body + objects:
            self.frame(m)
        self.frame({"op": P.END_DOCUMENT, "revision": self.revision,
                    "object_count": len(objects), "build_ms": 0})
        stats.update(objects=len(objects), cost=cost, wire_bytes=len(self.out) - start,
                     cache_units=self.used)
        return stats


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-o", "--output", required=True)
    ap.add_argument("--sequence", required=True)
    ap.add_argument("--format", choices=FORMATS, default="rgb555")
    ap.add_argument("--max-message", type=int, default=65536)
    ap.add_argument("--image-budget", type=int, default=1 << 20)
    ap.add_argument("--document-budget", type=int, default=0)
    ap.add_argument("--palette", type=int, default=256)
    ap.add_argument("--backgrounds", action="store_true")
    ap.add_argument("--no-adapt", action="store_true")
    ap.add_argument("--summary", action="store_true")
    a = ap.parse_args()
    if a.max_message < 8192:
        raise SystemExit("max_message must be at least 8192")
    g = Gen(a)
    profiles = load_profiles()
    g.out += P.server_preamble()            # the current version (0.1)
    g.frame({"op": P.HELLO_ACK, "session_id": 1, "max_message": 65536, "ping_interval": 30,
             "charset": 1, "pixel_format": g.fmt, "tlvs": []})
    g.frame({"op": P.PING, "token": 1})
    for name in a.sequence.split(","):
        st = g.document(name, profiles)
        if a.summary:
            print(json.dumps(st))
    Path(a.output).write_bytes(bytes(g.out))


if __name__ == "__main__":
    main()
