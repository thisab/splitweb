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
- glyphs (characters without a windows-1252 form, checkpoint 3.3) are taken first,
  within GLYPH_SHARE of the budget: they are small and part of the text.

Never the whole page: requests are element boxes, and a request covering most of a
large page area is refused (MAX_PAGE_SHARE).

The pixels come from a source, asked once for all the boxes in resolve():
- ShotSource: a full-page screenshot already taken (tests, stored captures);
- BandSource: screenshots of horizontal bands of the live page that cover the boxes,
  merged when they are close (checkpoint 3.2): the page area without bitmaps is never
  captured.
"""
import hashlib
import io
import time

MAX_DIM = 65535             # protocol limit of an image side
MAX_PAGE_SHARE = 0.5        # a bitmap never covers more than half the page's area
# Band merging (D-097). One Page.captureScreenshot call costs about as much as capturing
# one million more pixels in a call (host measurements on G1 and Wikipedia: about
# 100 ms per call, 0.06-0.09 ms per 1 000 px). Two bands are merged when the gap between
# them is smaller than that, measured in pixels at the band's width.
BAND_MERGE_PX = 1_000_000
# Glyphs (checkpoint 3.3, D-098): characters inside text, small, and part of what the
# text says ("P \u2260 NP"): they are chosen before the other bitmaps, within this share
# of the budget, so that a page full of images further up does not turn them into "?".
GLYPH_SHARE = 0.125
BAND_MAX_HEIGHT = 8192      # px: bounds one capture's decoded size (8192 x 640 x 3 = 15 MB)


class ShotSource:
    """The pixels of a full-page screenshot (decoded PIL image)."""
    def __init__(self, img):
        self.img = img
        self.width, self.height = img.width, img.height
        self.stats = {"captures": 0, "captured_px": 0, "capture_ms": 0}

    def grab(self, boxes):
        return {b: self.img.crop(b) for b in boxes}


class BandSource:
    """Screenshots of the live page, one per band of nearby boxes. page: Playwright Page
    whose layout is the one the snapshot was taken from; cdp: its CDP session.

    method "cdp" sends Page.captureScreenshot directly (clip, captureBeyondViewport,
    PNG; browser_protocol.json): no per-call preparation. "playwright" uses
    page.screenshot(), which prepares every call (animations paused, caret hidden)."""
    def __init__(self, page, width, height, merge_px=BAND_MERGE_PX, cdp=None, method="cdp"):
        self.page, self.width, self.height, self.merge_px = page, width, height, merge_px
        self.cdp, self.method = cdp, method if cdp is not None else "playwright"
        self.stats = {"captures": 0, "captured_px": 0, "capture_ms": 0}

    def bands(self, boxes):
        """[(x0, y0, x1, y1)] covering the boxes: boxes sorted by top, merged while the
        gap between them, at the merged width, is below self.merge_px pixels and the band
        stays within BAND_MAX_HEIGHT."""
        out = []
        for x0, y0, x1, y1 in sorted(boxes, key=lambda b: (b[1], b[0])):
            if out:
                bx0, by0, bx1, by1 = out[-1]
                gap_px = max(0, y0 - by1) * (max(bx1, x1) - min(bx0, x0))
                if gap_px < self.merge_px and max(by1, y1) - by0 <= BAND_MAX_HEIGHT:
                    out[-1] = (min(bx0, x0), by0, max(bx1, x1), max(by1, y1))
                    continue
            out.append((x0, y0, x1, y1))
        return out

    def grab(self, boxes):
        from PIL import Image
        t0 = time.monotonic()
        res = {}
        pending = list(boxes)
        for band in self.bands(boxes):
            bx0, by0, bx1, by1 = band
            png = self.shot(bx0, by0, bx1 - bx0, by1 - by0)
            img = Image.open(io.BytesIO(png)).convert("RGB")
            self.stats["captures"] += 1
            self.stats["captured_px"] += img.width * img.height
            rest = []
            for b in pending:
                if bx0 <= b[0] and by0 <= b[1] and b[2] <= bx1 and b[3] <= by1:
                    res[b] = img.crop((b[0] - bx0, b[1] - by0, b[2] - bx0, b[3] - by0))
                else:
                    rest.append(b)
            pending = rest
            del img
        self.stats["capture_ms"] += int((time.monotonic() - t0) * 1000)
        return res


    def shot(self, x, y, w, h):
        if self.method == "cdp":
            import base64
            r = self.cdp.send("Page.captureScreenshot", {
                "format": "png", "captureBeyondViewport": True,
                "clip": {"x": x, "y": y, "width": w, "height": h, "scale": 1}})
            return base64.b64decode(r["data"])
        return self.page.screenshot(full_page=True, type="png", animations="disabled", caret="hide",
                                    clip={"x": x, "y": y, "width": w, "height": h})


class Bitmaps:
    def __init__(self, source, fmt, palette, budget=None, page_area=None):
        self.source, self.fmt, self.palette = source, fmt, palette
        self.budget, self.page_area = budget, page_area
        self.requests = []          # (top, seq, kind, box, target)
        self.images = {}            # id -> (w, h, data)
        self.kinds = {}             # id -> kind of the first request that made it
        self.stats = {"bitmaps": 0, "bitmap_kinds": {}, "bitmap_reused": 0,
                      "bitmap_over_budget": 0, "bitmap_refused": 0, "bitmap_bytes": 0}

    def request(self, kind, x, y, w, h, clip, target):
        """Asks for the page's pixels of box (x, y, w, h) px, cut by clip. target
        receives the DRAW_IMAGE object, or None, at resolve()."""
        if self.source is None:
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
        x1, y1 = min(self.source.width, round(x + w)), min(self.source.height, round(y + h))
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
        used = glyph_used = 0
        st = self.stats
        reqs = sorted(self.requests, key=lambda r: (r[2] != "glyph", r[0], r[1]))
        pixels = self.source.grab({r[3] for r in reqs}) if reqs else {}
        for _, _, kind, box, target in reqs:
            x0, y0, x1, y1 = box
            w, h = x1 - x0, y1 - y0
            if box not in pixels:
                target(None)
                continue
            data = pack(pixels[box], self.fmt, self.palette)
            # The id names the content: the session's image cache, keyed by page and id,
            # then reuses an image the client already holds (a resize or a reload of the
            # same page) instead of sending it again.
            lid = (w, h, hashlib.sha1(data).hexdigest()[:20])
            if lid in self.images:
                st["bitmap_reused"] += 1
            else:
                cost = P().image_cost(w, h, self.fmt)       # PROTOCOL.md 4.3
                glyph = kind == "glyph"
                if self.budget is not None and (used + cost > self.budget or glyph and
                                                glyph_used + cost > GLYPH_SHARE * self.budget):
                    st["bitmap_over_budget"] += 1
                    target(None)
                    continue
                used += cost
                glyph_used += cost if glyph else 0
                self.images[lid] = (w, h, data)
                self.kinds[lid] = kind
                st["bitmap_bytes"] += len(data)
            st["bitmaps"] += 1
            st["bitmap_kinds"][kind] = st["bitmap_kinds"].get(kind, 0) + 1
            target({"op": P().DRAW_IMAGE, "image_id": lid, "dest": (x0 * 64, y0 * 64, w * 64, h * 64)})
        st["images"] = len(self.images)
        st.update(self.source.stats if self.source else {})
        return self.images
