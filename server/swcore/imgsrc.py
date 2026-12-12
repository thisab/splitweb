"""Image sources, capture limits and the per-session candidate store (C2g g3; D-137 U6-U8, U16).

Between the page builders (the browsing pipeline in its worker thread, the synthetic server in
its session thread) and the planner (`imgplan`):
- content keys (U8): (kind, width, height, SHA-256 of the source samples), no URL;
- 8-bit RGB sources from packed pixel data (U16: the synthetic workloads);
- `CaptureLimits` (U6, C1-C3): which crops of one document are captured at all;
- `CandidateStore` (U7): the candidates of one session, encoded once per content, bounded.

Nothing here is shared between sessions. A store belongs to one thread: the worker thread of a
browsing session, or the session thread of a synthetic session.
"""
import hashlib
from collections import OrderedDict, deque

from . import imgenc as E
from .imgplan import CACHE_FULL, TOO_LARGE, UNAVAILABLE

C2_FACTOR = 16                  # U6 C2: sum of S of the crops captured <= 16 x (A - R)
C3_PIXELS = 8 * 1024 * 1024     # U6 C3: source pixels captured per document (8 Mpx)
LRU_BYTES = 16 * 1024 * 1024    # U7: stored bytes of the entries no recent page uses
PINNED_PAGES = 2                # U7: entries of the two most recent pages are kept
PIXEL, MASK1, MASK2 = "pixel", "mask1", "mask2"
MASK_KIND = {E.MASK1: MASK1, E.MASK2: MASK2}


def content_key(kind, width, height, samples):
    """U8: the key of an image's content. `samples` are 8-bit RGB bytes (pixel images, rows top
    first, no padding) or the packed mask bytes."""
    return (kind, width, height, hashlib.sha256(samples).hexdigest())


def pixel_key(img):
    return content_key(PIXEL, img.width, img.height, img.tobytes())


def expand(v, bits):
    """PROTOCOL.md §4.7: a component of `bits` bits widened to 8 by bit replication."""
    return (v << (8 - bits)) | (v >> (2 * bits - 8))


def rgb_from_packed(width, height, data, fmt, palette=()):
    """U16: the 8-bit RGB Pillow image of packed pixel data in a session format: RGB555 and
    RGB565 components widened by replication (e(v) = (v << 3) | (v >> 2) for 5 bits), PAL8
    through the palette, RGB888 from B, G, R order."""
    import numpy as np
    from PIL import Image
    st = E.stride(width, fmt)
    rows = np.frombuffer(bytes(data), dtype=np.uint8)[:st * height].reshape(height, st)
    if fmt == E.PAL8:
        pal = np.zeros((256, 3), dtype=np.uint8)
        pal[:len(palette)] = np.asarray(palette, dtype=np.uint8).reshape(-1, 3)
        rgb = pal[rows[:, :width]]
    elif fmt in (E.RGB555, E.RGB565):
        v = rows[:, :width * 2].copy().view("<u2").astype(np.uint32)
        if fmt == E.RGB555:
            r, g, b = (v >> 10) & 31, (v >> 5) & 31, v & 31
            gb = 5
        else:
            r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
            gb = 6
        rgb = np.stack([expand(r, 5), expand(g, gb), expand(b, 5)], axis=-1).astype(np.uint8)
    elif fmt == E.RGB888:
        rgb = rows[:, :width * 3].reshape(height, width, 3)[..., ::-1]
    else:
        raise E.EncodeError(f"format {fmt} is not a pixel format")
    return Image.fromarray(np.ascontiguousarray(rgb), "RGB")


def rgb_from_function(width, height, pixel):
    """U16: a scene's pixel function (x, y) -> (r, g, b), evaluated to an 8-bit RGB image."""
    from PIL import Image
    data = bytearray(width * height * 3)
    i = 0
    for y in range(height):
        for x in range(width):
            data[i:i + 3] = bytes(pixel(x, y))
            i += 3
    return Image.frombytes("RGB", (width, height), bytes(data))


class CaptureLimits:
    """U6: which crops of one document are captured. `admit()` is called in planner order
    (glyphs first, then top to bottom, then left to right) and returns None (capture it) or the
    placeholder reason of a crop that is not captured. A crop already admitted (the same box)
    is admitted again without counting twice; two boxes with the same pixels count twice,
    since their content is known only after the capture. `limits` None: no client limits
    (tools and tests), only C3."""

    def __init__(self, limits, fmt):
        self.limits, self.fmt = limits, fmt
        self.room = None if limits is None else limits.image_budget - limits.decode_reserve
        self.admitted = set()
        self.conditional = {}               # box -> (TOO_LARGE or CACHE_FULL, smallest factor counted): admitted only to be reduced (D6.2)
        self.s_total = self.px_total = 0
        self.stats = {"c1": 0, "too_large": 0, "c2": 0, "c3": 0}

    def admit(self, box, width, height, shrink=False):
        """`shrink`: the crop may be reduced (D6.2: IMAGE_STRETCH negotiated, a kind that may be
        reduced). A box that would be TOO_LARGE or CACHE_FULL at its own size is then captured
        when some ladder reduction would not be, and listed in `conditional` with the reason it
        gets if no reduction is accepted and the smallest such factor; its S is counted at that
        factor, and the crop is never sent at a smaller one, so C2 holds for what is sent."""
        if box in self.admitted:
            return None
        if self.room == 0:
            self.stats["c1"] += 1                       # C1 (B7, B8)
            return TOO_LARGE
        s = E.decoded_size(width, height, self.fmt)
        why = None
        if self.limits is not None and E.hopeless(width, height, self.fmt, self.limits.per_image):
            why = TOO_LARGE                             # no form could be eligible (U2)
        elif self.room is not None and self.s_total + s > C2_FACTOR * self.room:
            why = CACHE_FULL
        if why is not None:
            if shrink and self.px_total + width * height <= C3_PIXELS:
                from .imgresize import ladder_for
                for f, (rw, rh) in ladder_for(width, height):
                    sf = E.decoded_size(rw, rh, self.fmt)
                    if (not (self.limits is not None and E.hopeless(rw, rh, self.fmt, self.limits.per_image))
                            and (self.room is None or self.s_total + sf <= C2_FACTOR * self.room)):
                        self.admitted.add(box)
                        self.conditional[box] = (why, f)
                        self.s_total += sf
                        self.px_total += width * height
                        return None
            self.stats["too_large" if why == TOO_LARGE else "c2"] += 1
            return why
        if self.px_total + width * height > C3_PIXELS:
            self.stats["c3"] += 1
            return UNAVAILABLE
        self.admitted.add(box)
        self.s_total += s
        self.px_total += width * height
        return None


class CandidateStore:
    """U7: the candidates of one session, keyed by (content key, F, SHA-256 of the palette,
    enabled codec set, low quality step, k). The entries of the PINNED_PAGES most recent pages
    are kept; the others form an LRU bounded at LRU_BYTES of stored bytes. Stored forms are
    pruned for the session's limits (`imgenc.prune`). Owned by one thread."""

    def __init__(self, policy, limits=None, lru_bytes=LRU_BYTES):
        self.policy, self.limits, self.lru_bytes = policy, limits, lru_bytes
        pal = bytes(v for c in policy.palette for v in c)
        self.suffix = (policy.fmt, hashlib.sha256(pal).hexdigest() if pal else "",
                       tuple(c for c, on in ((E.DEFLATE, policy.deflate), (E.JPEG, policy.jpeg)) if on),
                       policy.q_low, policy.k)
        self.entries = OrderedDict()            # full key -> Candidate, least recently used first
        self.pages = deque(maxlen=PINNED_PAGES)  # full keys of the most recent pages
        self.current = set()                    # full keys used by the page being built
        self.stats = {"encoded": 0, "hits": 0, "evicted": 0, "pruned_bytes": 0, "encode_ms": 0.0}

    def full_key(self, ckey):
        return (ckey,) + self.suffix

    def _get(self, ckey):
        k = self.full_key(ckey)
        self.current.add(k)
        c = self.entries.get(k)
        if c is not None:
            self.entries.move_to_end(k)
            self.stats["hits"] += 1
        return k, c

    def _put(self, k, c):
        if self.limits is not None:
            self.stats["pruned_bytes"] += E.prune(c, self.limits.per_image)
        self.entries[k] = c
        self.stats["encoded"] += 1
        self.stats["encode_ms"] += c.encode_ms
        return c

    def pixel(self, ckey, img):
        """The candidate of a pixel image (8-bit RGB Pillow image), encoded on first use."""
        k, c = self._get(ckey)
        if c is None:
            lim = None if self.limits is None else self.limits.per_image
            c = self._put(k, E.pixel_candidate(img, self.policy, lim))
        return c

    def mask(self, ckey, width, height, fmt, data):
        k, c = self._get(ckey)
        if c is None:
            lim = None if self.limits is None else self.limits.per_image
            c = self._put(k, E.mask_candidate(width, height, fmt, data, self.policy, lim))
        return c

    def stored_bytes(self):
        return sum(c.stored_bytes for c in self.entries.values())

    def unpin(self, ckey):
        """The page being built does not use this candidate after all (D6.2: an original or an
        intermediate reduction that a smaller image replaced): it is not pinned with the page and
        falls under the LRU bound like any other entry."""
        self.current.discard(self.full_key(ckey))

    def page_done(self):
        """The page being built is complete: it becomes the most recent page, and the entries
        that neither of the PINNED_PAGES most recent pages uses are evicted beyond
        LRU_BYTES, least recently used first."""
        self.pages.append(self.current)
        self.current = set()
        pinned = set().union(*self.pages)
        free = [k for k in self.entries if k not in pinned]
        total = sum(self.entries[k].stored_bytes for k in free)
        for k in free:                          # least recently used first
            if total <= self.lru_bytes:
                break
            total -= self.entries.pop(k).stored_bytes
            self.stats["evicted"] += 1

    def clear(self):
        self.entries.clear()
        self.pages.clear()
        self.current = set()
