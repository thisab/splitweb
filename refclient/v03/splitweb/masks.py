"""Reference renderer for coverage masks (PROTOCOL.md §9.9.4 and §9.9.5).

It draws on an RGB canvas with 8-bit channels, where a solid fill of colour C stores C
exactly. Rule 2 of §9.9.5 (full coverage equals the client's own solid fill) then means
the pixel becomes C, and rule 3 gives exactly the reference value R: the tolerance of
§9.9.5 is for displays with fewer levels, which this canvas does not model.

Integer arithmetic only. Rows and columns outside the canvas, the clip or the painted
area are never touched, so drawing a mask in parts gives the same pixels as drawing it
whole (§9.9.4).
"""
from .protocol import MASK1, MASK2, PIXEL_FORMATS, fx_round, image_stride  # noqa: F401

MASK_MAX = {MASK1: 1, MASK2: 3}


def coverage(data, stride, fmt, x, y):
    """§9.9.1: the value of pixel (x, y) of a mask resource."""
    row = y * stride
    if fmt == MASK1:
        return (data[row + x // 8] >> (7 - x % 8)) & 1
    if fmt == MASK2:
        return (data[row + x // 4] >> (6 - 2 * (x % 4))) & 3
    raise ValueError(f"format {fmt} is not a coverage format")


def reference(v, c, d):
    """§9.9.5 rule 3: the reference value of one 8-bit channel for MASK2 coverage v."""
    num = v * c + (3 - v) * d + 1          # at most 3 * 255 + 1 = 766 (§11.1)
    return num // 3


class Canvas:
    """width x height pixels of (r, g, b)."""

    def __init__(self, width, height, background=(255, 255, 255)):
        self.width, self.height = width, height
        if callable(background):
            self.px = [background(x, y) for y in range(height) for x in range(width)]
        else:
            self.px = [tuple(background)] * (width * height)

    def copy(self):
        c = Canvas(0, 0)
        c.width, c.height, c.px = self.width, self.height, list(self.px)
        return c

    def get(self, x, y):
        return self.px[y * self.width + x]

    def set(self, x, y, rgb):
        self.px[y * self.width + x] = rgb


def device_box(rect):
    """§2.3: device columns [x0, x1) and rows [y0, y1) of an fx rectangle."""
    x, y, w, h = rect
    return fx_round(x), fx_round(y), fx_round(x + w), fx_round(y + h)


def intersect(a, b):
    return max(a[0], b[0]), max(a[1], b[1]), min(a[2], b[2]), min(a[3], b[3])


def draw_mask(canvas, mask, color, dest, clip=None, area=None):
    """Draw one DRAW_MASK. mask: {"w", "h", "fmt", "data"} as the checker holds it;
    color: (r, g, b); dest and clip: fx rectangles (§9.2); area: the device rectangle
    being painted (x0, y0, x1, y1), default the whole canvas. Returns the number of
    pixels changed."""
    fmt, w, h, data = mask["fmt"], mask["w"], mask["h"], mask["data"]
    m = MASK_MAX[fmt]
    stride = image_stride(w, fmt)
    x0, y0 = fx_round(dest[0]), fx_round(dest[1])          # §9.9.4
    box = (0, 0, canvas.width, canvas.height)
    if area is not None:
        box = intersect(box, area)
    if clip is not None:
        box = intersect(box, device_box(clip))
    box = intersect(box, (x0, y0, x0 + w, y0 + h))
    changed = 0
    for dy in range(box[1], box[3]):
        j = dy - y0
        for dx in range(box[0], box[2]):
            v = coverage(data, stride, fmt, dx - x0, j)
            if v == 0:
                continue                                   # rule 1: unchanged
            if v == m:
                new = tuple(color)                         # rule 2: the solid fill
            else:
                d = canvas.get(dx, dy)                     # rule 3
                new = tuple(reference(v, c, dc) for c, dc in zip(color, d))
            if new != canvas.get(dx, dy):
                changed += 1
            canvas.set(dx, dy, new)
    return changed


def is_mask_format(fmt):
    return fmt in PIXEL_FORMATS and PIXEL_FORMATS[fmt][2] == "coverage"
