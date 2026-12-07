"""Selective bitmap fallback (milestone 2 phase 3, checkpoint 3.1, D-096).

Content the conversion cannot express with protocol primitives (an <img>, an inline
<svg>, a <canvas>, a masked icon, an icon-font glyph) is shown as a bitmap cropped from
Chromium's screenshot of the page, at the element's box: same position and size, the
ancestors' clip applied, in the element's paint order. Everything else stays native.

During conversion the converter only *asks* for bitmaps (request()); resolve() then
chooses which ones are made:
- the protocol has no transparency: a crop holds what Chromium painted in that box,
  background included, so it is exact where it is placed;
- identical crops (same size and pixels, in the client's pixel format) are one image,
  drawn as many times as needed, and charged once;
- the client's image cache (LIMITS image_cache, PROTOCOL.md 10.5) bounds the total:
  requests are taken from the top of the page down, so what the reader sees first is
  kept, and the rest is left out and counted (the session's own cache accounting,
  swcore build(), still applies when sending);
- a single image larger than the whole budget is left out.

Never the whole page: requests are element boxes, and a request covering most of a
large page area is refused (MAX_PAGE_SHARE).
"""
import hashlib

MAX_DIM = 65535             # protocol limit of an image side
MAX_PAGE_SHARE = 0.5        # a bitmap never covers more than half the page's area


class Bitmaps:
    def __init__(self, img, fmt, palette, budget=None, page_area=None):
        self.img, self.fmt, self.palette = img, fmt, palette
        self.budget, self.page_area = budget, page_area
        self.requests = []          # (top, seq, kind, box, clip, target)
        self.images = {}            # id -> (w, h, data)
        self.stats = {"bitmaps": 0, "bitmap_kinds": {}, "bitmap_reused": 0,
                      "bitmap_over_budget": 0, "bitmap_refused": 0, "bitmap_bytes": 0}

    def request(self, kind, x, y, w, h, clip, target):
        """Asks for the screenshot's pixels of box (x, y, w, h) px, cut by clip. target
        receives the DRAW_IMAGE object, or None, at resolve()."""
        if self.img is None:
            return False
        box = self.pixel_box(x, y, w, h, clip)
        if box is None:
            return False
        x0, y0, x1, y1 = box
        if self.page_area and (x1 - x0) * (y1 - y0) > MAX_PAGE_SHARE * self.page_area:
            self.stats["bitmap_refused"] += 1
            return False
        self.requests.append((y0, len(self.requests), kind, box, target))
        return True

    def pixel_box(self, x, y, w, h, clip):
        # Chromium paints replaced content snapped to whole pixels: round both edges
        x0, y0 = max(0, round(x)), max(0, round(y))
        x1, y1 = min(self.img.width, round(x + w)), min(self.img.height, round(y + h))
        if clip is not None:
            x0, y0 = max(x0, round(clip[0])), max(y0, round(clip[1]))
            x1 = min(x1, round(clip[0] + clip[2]))
            y1 = min(y1, round(clip[1] + clip[3]))
        if x1 - x0 < 1 or y1 - y0 < 1 or x1 - x0 > MAX_DIM or y1 - y0 > MAX_DIM:
            return None
        return x0, y0, x1, y1

    def resolve(self):
        """Makes the bitmaps, top of the page first, within the budget; calls each
        request's target with its DRAW_IMAGE object or None."""
        from .convert import P, pack
        used = 0
        st = self.stats
        for _, _, kind, (x0, y0, x1, y1), target in sorted(self.requests, key=lambda r: (r[0], r[1])):
            w, h = x1 - x0, y1 - y0
            data = pack(self.img.crop((x0, y0, x1, y1)), self.fmt, self.palette)
            # The id names the content: the session's image cache, keyed by page and id,
            # then reuses an image the client already holds (a resize or a reload of the
            # same page) instead of sending it again.
            lid = (w, h, hashlib.sha1(data).hexdigest()[:20])
            if lid in self.images:
                st["bitmap_reused"] += 1
            else:
                cost = P().image_cost(w, h, self.fmt)       # PROTOCOL.md 4.3
                if self.budget is not None and used + cost > self.budget:
                    st["bitmap_over_budget"] += 1
                    target(None)
                    continue
                used += cost
                self.images[lid] = (w, h, data)
                st["bitmap_bytes"] += len(data)
            st["bitmaps"] += 1
            st["bitmap_kinds"][kind] = st["bitmap_kinds"].get(kind, 0) + 1
            target({"op": P().DRAW_IMAGE, "image_id": lid, "dest": (x0 * 64, y0 * 64, w * 64, h * 64)})
        st["images"] = len(self.images)
        return self.images
