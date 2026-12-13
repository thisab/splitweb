"""Adaptive image resolution for protocol 0.4 (D6.2): which captured crops are reduced before they
are encoded, and by how much. Server side only; the protocol, the client and the encoding rules of
`imgenc` are unchanged (a reduced image is an ordinary image drawn into the box it was cut from:
DRAW_IMAGE with IMAGE_STRETCH, PROTOCOL.md section 9.4).

Three independent stages (docs/d/D6.2-ADAPTIVE-RESIZING.md):
1. classification: a conservative photograph test on the pixels (`classify`);
2. resolution: the smallest sufficient reduction from LADDER that the fidelity floor accepts
   (`Strategy.passes`, `Strategy.plan_performance`, and the availability fit in browsing/bitmaps);
3. codec: unchanged, `imgenc.pixel_candidate` on the image that results.

Everything here is a pure function of its inputs except `Strategy`, one object per session whose
caches are bounded and keyed by the content key of the original pixels, so nothing is shared
between sessions and nothing grows without limit.
"""
import time
import zlib
from collections import OrderedDict
from dataclasses import dataclass

import numpy as np
from PIL import Image

from . import imgenc as E

LADDER = (1.5, 2.0, 3.0, 4.0)                     # D6 stage 2 candidates
MODES = ("off", "availability", "balanced", "speed")
SETTINGS = ("auto",) + MODES                      # the values of --image-resize
RESIZABLE_KINDS = frozenset({"img", "video", "canvas"})   # not svg, masked icons, effects, fonts, glyphs
# Soft performance targets: sent pixels of one image / of the images one viewport-high window
# touches (D6 stage 2; provisional, supported by docs/d/D6.2-ADAPTIVE-RESIZING.md)
BUDGETS = {"balanced": (250_000, 500_000), "speed": (100_000, 250_000)}
CACHE_ENTRIES = 4096                              # per session, per cache (tiny entries)

# the SSIM window of the D6 study: 11 x 11 Gaussian, sigma 1.5, K1 0.01, K2 0.03, L 255
_x = np.arange(11, dtype=np.float64) - 5
_G = np.exp(-_x * _x / (2 * 1.5 * 1.5))
_G = (_G / _G.sum()).astype(np.float32)
_C1, _C2 = (0.01 * 255) ** 2, (0.03 * 255) ** 2


@dataclass(frozen=True)
class Config:
    """The thresholds of the policy. Provisional engineering values, not protocol constants."""
    mode: str = "availability"
    ratio_min: float = 4.0         # zlib(RGB888) / JPEG(q75) of the analysis image
    top16_max: float = 0.4         # share of pixels in the 16 most common colours
    colours_min: int = 256
    grey_levels_min: int = 128     # an exactly grey crop has at most 256 values: half of them (D6.2 review)
    min_side: int = 64             # no image with a smaller side is reduced
    ssim_min: float = 0.80         # SSIM on luma of reduce + nearest stretch against the crop
    analysis_px: int = 262_144     # classification looks at strips of this many pixels at most
    ssim_px: int = 1_000_000       # the fidelity measure looks at bands of this many pixels at most

    def __post_init__(self):
        if self.mode not in MODES:
            raise ValueError(f"image resize mode {self.mode!r}")

    @property
    def image_px(self):
        return BUDGETS[self.mode][0] if self.mode in BUDGETS else None

    @property
    def view_px(self):
        return BUDGETS[self.mode][1] if self.mode in BUDGETS else None

    @property
    def performance(self):
        return self.mode in BUDGETS

    @property
    def enabled(self):
        return self.mode != "off"


def resolve_mode(setting, fmt):
    """The concrete mode of a session. `auto` uses only what the HELLO tells the server.
    RGB565 is offered only by a client that verified its display draws 5-6-5 sources exactly
    (D-159): a stretched draw costs what a 1:1 draw does, so the balanced policy applies. Every
    other format keeps the availability policy, because it does not say how expensive a stretched
    draw is: PAL8 is offered on an 8 bpp display (stretch cheap) and also by the 2 MiB memory
    profile on a high-colour display, where reducing doubled the cached repaint on the P233
    (D6.2 section 11.2); RGB555 is native, a 5-6-5 fallback, or 24/32 bpp (likewise); RGB888 is not
    offered by the production client. An explicit value applies to every session."""
    if setting not in SETTINGS:
        raise ValueError(f"--image-resize {setting!r}")
    if setting != "auto":
        return setting
    return "balanced" if fmt == E.RGB565 else "availability"


# ------------------------------------------------------------------ geometry

def reduced_size(w, h, f):
    return max(1, round(w / f)), max(1, round(h / f))


def ladder_for(w, h):
    """[(f, (rw, rh))] for the ladder steps that change the size, smallest reduction first."""
    out, last = [], (w, h)
    for f in LADDER:
        s = reduced_size(w, h, f)
        if s != last and min(s) >= 1:
            out.append((f, s))
            last = s
    return out


def reduce_image(img, f):
    """The crop reduced by f (area average: Pillow BOX), as the study's trial reduction."""
    return img.resize(reduced_size(img.width, img.height, f), Image.BOX)


# ------------------------------------------------------------ classification

@dataclass
class Class:
    photo: bool
    why: str                       # the first test that protects the image, or "photograph"
    ratio: float = 0.0
    top16: float = 0.0
    colours: int = 0
    ms: float = 0.0


def analysis_array(a, cap):
    """The pixels classification looks at: the whole image when it has at most `cap` pixels,
    else strips of 32 rows (a quarter of the rows), which keep the rows' horizontal and the
    strips' vertical redundancy that the compressors see."""
    h, w, _ = a.shape
    if h * w <= cap:
        return a
    strip = 32
    period = max(strip + 1, int(round(strip / 0.25)))
    return np.ascontiguousarray(np.concatenate([a[r:r + strip] for r in range(0, h, period)], axis=0))


def classify(img, cfg):
    """Conservative photograph test (D6 stage 2 section 5): the image is a photograph only when
    it is large enough, RGB888 compresses at least `ratio_min` times worse with zlib than with
    JPEG q75, it has at least `colours_min` colours and no flat-colour concentration (top16).
    Text, user-interface graphics, line art, sprites and gradients fail it. Independent of the
    codec the session will choose. Exact grey (every pixel R = G = B, the same exact test as
    `imgenc.achromatic`; no tolerance, no conversion) changes two things only: the JPEG mode used
    for the ratio, and the colour gate, which for such a crop counts its grey levels against
    `grey_levels_min` (a grey image cannot have 256 colours unless it uses every level)."""
    t0 = time.perf_counter()
    w, h = img.size
    if min(w, h) < cfg.min_side:
        return Class(False, f"side below {cfg.min_side}")
    a = analysis_array(np.asarray(img), cfg.analysis_px)
    a = np.ascontiguousarray(a)
    zl = len(zlib.compress(a.tobytes(), 6))
    full = np.asarray(img)
    grey = bool((full[..., 0] == full[..., 1]).all() and (full[..., 1] == full[..., 2]).all())
    pil = Image.fromarray(a)
    jb = len(E.encode_jpeg(pil, 75, "4:2:0", grey=grey))
    ratio = zl / max(1, jb)
    if ratio < cfg.ratio_min:
        return Class(False, f"compression ratio {ratio:.1f} below {cfg.ratio_min}", ratio,
                     ms=(time.perf_counter() - t0) * 1000)
    packed = (a[..., 0].astype(np.uint32) << 16) | (a[..., 1].astype(np.uint32) << 8) | a[..., 2]
    _, counts = np.unique(packed, return_counts=True)
    top16 = float(np.sort(counts)[-16:].sum()) / packed.size
    ms = (time.perf_counter() - t0) * 1000
    if len(counts) < (cfg.grey_levels_min if grey else cfg.colours_min):
        return Class(False, f"{len(counts)} {'grey levels' if grey else 'colours'}", ratio, top16, len(counts), ms)
    if top16 > cfg.top16_max:
        return Class(False, f"flat colours {top16:.2f}", ratio, top16, len(counts), ms)
    return Class(True, "photograph", ratio, top16, len(counts), ms)


# ------------------------------------------------------------------ fidelity

def _luma(a):
    a = a.astype(np.float32)
    return 0.299 * a[..., 0] + 0.587 * a[..., 1] + 0.114 * a[..., 2]


def _filt(a):
    """Separable 11 x 11 Gaussian, valid region only."""
    n = 11
    h, w = a.shape
    t = sum(_G[k] * a[:, k:w - n + 1 + k] for k in range(n))
    return sum(_G[k] * t[k:h - n + 1 + k, :] for k in range(n))


def ssim_y(orig, red, max_px=1_000_000, band=48):
    """SSIM of the luma of `orig` (uint8 RGB array) against `red` (the reduced array, stretched
    back by nearest sample as the client draws it), the mean over the valid region of an 11 x 11
    Gaussian window. Computed in overlapping row bands that stay in the cache: equal to the
    whole-image value (difference below 1e-6 on the corpus) and about 4.6 times faster. Above
    `max_px` pixels, evenly spaced bands that cover about `max_px` of them are used."""
    h, w, _ = orig.shape
    rh, rw = red.shape[:2]
    if h < 11 or w < 11:
        return 1.0 if np.array_equal(orig, red) else 0.0
    ri = (np.arange(h) * rh) // h
    ci = (np.arange(w) * rw) // w
    span = band + 10
    if h * w <= max_px or h <= span:
        starts = list(range(0, max(1, h - 10), band))
    else:
        n = max(1, int(max_px // (w * band)))
        starts = [int(round(i * (h - span) / max(1, n - 1))) for i in range(n)] if n > 1 else [(h - span) // 2]
    tot, cnt = 0.0, 0
    for r in starts:
        r1 = min(h, r + span)
        if r1 - r < 11:
            continue
        x = _luma(orig[r:r1])
        y = _luma(red[ri[r:r1]][:, ci])
        mx, my = _filt(x), _filt(y)
        sxx, syy, sxy = _filt(x * x) - mx * mx, _filt(y * y) - my * my, _filt(x * y) - mx * my
        m = ((2 * mx * my + _C1) * (2 * sxy + _C2)) / ((mx * mx + my * my + _C1) * (sxx + syy + _C2))
        tot += float(m.sum(dtype=np.float64))
        cnt += m.size
    return tot / cnt if cnt else 1.0


# ------------------------------------------------------- document-level fit

def doc_demand(cands, lim):
    """What the planner will need for these candidates (IMAGES.md section 11.4): (demand, room,
    count). `demand` is the encoded cost of the preferred forms, or of the pressure forms when the
    preferred ones do not fit; `room` is A - max(R, D). An image with no eligible form counts
    nothing here (it is TOO_LARGE)."""
    per = lim.per_image
    prefs = []
    for c in cands:
        f = c.preferred(per)
        if f is not None:
            prefs.append((c, f))
    d_new = max((c.decoded_cost for c, f in prefs if f != E.RAW), default=0)
    room = lim.image_budget - max(lim.decode_reserve, d_new)
    total = sum(64 + c.size(f) for c, f in prefs)
    if total > room:
        total = sum(64 + c.size(c.pressure_form(per)) for c, f in prefs)
    return total, room, len(prefs)


# ----------------------------------------------------------------- strategy

class Strategy:
    """The resizing state of one session: configuration, the negotiated facts it depends on and
    bounded caches of classification and fidelity results. Used from the session's worker thread
    only. `stretch` is whether IMAGE_STRETCH was negotiated (without it nothing is reduced)."""

    def __init__(self, cfg, fmt, stretch):
        self.cfg, self.fmt, self.stretch = cfg, fmt, bool(stretch)
        self.classes = OrderedDict()        # content key -> Class
        self.fid = OrderedDict()            # content key -> {f: SSIM} (at most len(LADDER) entries each)
        self.stats = {"classified": 0, "class_hits": 0, "photos": 0, "ssim_runs": 0, "ssim_hits": 0,
                      "reduced": 0, "classify_ms": 0.0, "ssim_ms": 0.0, "reduce_ms": 0.0,
                      "protected": {}, "unmet_view": 0}

    @property
    def active(self):
        return self.cfg.enabled and self.stretch

    def _put(self, cache, k, v):
        cache[k] = v
        cache.move_to_end(k)
        while len(cache) > CACHE_ENTRIES:
            cache.popitem(last=False)

    def classify(self, key, img):
        c = self.classes.get(key)
        if c is not None:
            self.classes.move_to_end(key)
            self.stats["class_hits"] += 1
            return c
        c = classify(img, self.cfg)
        self._put(self.classes, key, c)
        st = self.stats
        st["classified"] += 1
        st["classify_ms"] += c.ms
        if c.photo:
            st["photos"] += 1
        else:
            kind = c.why.split(" ")[0]
            st["protected"][kind] = st["protected"].get(kind, 0) + 1
        return c

    def ssim(self, key, img, f, red=None):
        """SSIM of the crop reduced by f. Cached; the reduced image is made when none is given."""
        d = self.fid.get(key)
        if d is not None:
            self.fid.move_to_end(key)
            if f in d:
                self.stats["ssim_hits"] += 1
                return d[f]
        t0 = time.perf_counter()
        if red is None:
            red = reduce_image(img, f)
        v = ssim_y(np.asarray(img), np.asarray(red), self.cfg.ssim_px)
        self.stats["ssim_runs"] += 1
        self.stats["ssim_ms"] += (time.perf_counter() - t0) * 1000
        if d is None:
            d = {}
            self._put(self.fid, key, d)
        d[f] = v
        return v

    def passes(self, key, img, f, skip=True):
        """The crop may be reduced by f: it is a photograph and the measured SSIM_y of the reduction
        is at or above the floor. A factor is measured once (cached); a pass is never inferred.
        SSIM is not monotone in the factor (on the D6 corpus 15 of 64 images score lower at x1.5
        than at x2, by up to 0.016), and the absence of counterexamples among 2, 3 and 4 proves
        nothing. `skip` (the performance policy): a factor above a measured failure at 2 or more
        is skipped without a measurement, a conservative saving that may forgo a valid reduction
        but never fidelity. The availability policy passes skip=False: there the alternative is a
        placeholder, so every admissible factor is measured."""
        if f <= 1.0:
            return True
        if not self.classify(key, img).photo:
            return False
        floor = self.cfg.ssim_min
        if skip:
            for g, v in (self.fid.get(key) or {}).items():
                if 2.0 <= g < f and v < floor:
                    return False
        return self.ssim(key, img, f) >= floor

    def first_passing(self, key, img, factors, skip=True):
        """The first of `factors` (in the order given) that passes, or None."""
        for f in factors:
            if self.passes(key, img, f, skip):
                return f
        return None

    def reduce(self, img, f):
        t0 = time.perf_counter()
        red = reduce_image(img, f)
        self.stats["reduce_ms"] += (time.perf_counter() - t0) * 1000
        self.stats["reduced"] += 1
        return red

    def largest_ok(self, key, img, up_to):
        """The largest ladder factor not above `up_to` that passes, or 1.0 (performance policy).
        The factors of 2 and more are tried upwards and the first failure ends them (a larger
        factor that would pass is forgone: conservative early termination, see `passes`); x1.5 is
        tried only when none passes. A photograph that fails the floor costs two measurements."""
        w, h = img.size
        steps = [f for f, _ in ladder_for(w, h) if f <= up_to]
        best = None
        for f in (f for f in steps if f >= 2.0):
            if not self.passes(key, img, f):
                break
            best = f
        if best is not None:
            return best
        return 1.5 if 1.5 in steps and self.passes(key, img, 1.5) else 1.0

    # ------------------------------------------------- availability policy (P1)

    def admit_factor(self, key, img, fmt, per_image, f_min=1.0):
        """The smallest ladder factor, at least `f_min` (what capture admission counted), at which
        this crop could be encoded at all (some form eligible under `per_image`) and that the
        fidelity floor accepts, or None: the crop is not a photograph, or no accepted reduction is
        small enough (it stays a placeholder). Every admissible factor is measured until one
        passes (no skipping: the alternative is a placeholder). The result is never below `f_min`,
        so the decoded size reserved at capture (rule C2) is never exceeded."""
        w, h = img.size
        ok = [f for f, (rw, rh) in ladder_for(w, h)
              if f >= f_min and not (per_image is not None and E.hopeless(rw, rh, fmt, per_image))]
        return self.first_passing(key, img, ok, skip=False)

    def fit(self, slots, lim, fmt, encode):
        """Reduces photographs until the document's encoded demand fits what the client can hold
        (the planner's own formulas, `doc_demand`), or nothing more can be reduced. `slots` maps a
        content key to a dict {"img": the crop now held (reduced or not), "orig": the original
        crop, "f": its factor, "cand": its candidate, "resizable": bool}; `encode(img)` returns
        the (key, candidate) of a crop. A crop with no eligible form is reduced first; otherwise
        the largest reducible encoded cost goes one step down the ladder at a time, so each image
        gets the smallest reduction that suffices. Count exhaustion (`max_images`) is not helped
        by this. Factors only grow (what capture admission reserved stays an upper bound), and
        every larger factor is measured before an image is given up (no skipping, as in
        `admit_factor`). Returns the number of steps made. Slots are updated in place."""
        if not self.active or lim is None:
            return 0
        per = lim.per_image
        steps = 0
        while True:
            cs = [s["cand"] for s in slots.values() if s["cand"] is not None]
            demand, room, _ = doc_demand(cs, lim)
            unfit = [k for k, s in slots.items() if s["cand"] is not None and s["cand"].preferred(per) is None]
            if demand <= room and not unfit:
                return steps
            fitting = sorted(
                (k for k, s in slots.items() if s["cand"] is not None and k not in unfit),
                key=lambda k: (-slots[k]["cand"].size(slots[k]["cand"].preferred(per)),
                               -slots[k]["cand"].decoded_cost, repr(k)))
            # an image with no eligible form first; one that cannot be reduced does not stop the
            # others from being reduced while the demand exceeds the room
            pool = unfit + (fitting if demand > room else [])
            moved = False
            for k in pool:
                s = slots[k]
                if not s["resizable"]:
                    continue
                nxt = [f for f, _ in ladder_for(*s["orig"].size) if f > s["f"]]
                if k in unfit:
                    nxt = [f for f in nxt if not E.hopeless(*reduced_size(*s["orig"].size, f), fmt, per)] or nxt
                f = self.first_passing(k, s["orig"], nxt, skip=False)
                if f is None:
                    continue
                red = self.reduce(s["orig"], f)
                s["img"], s["f"] = red, f
                s["key"], s["cand"] = encode(red)
                steps += 1
                moved = True
                break
            if not moved:
                return steps

    # ------------------------------------------------- performance policy (P2)

    def plan_performance(self, images, view_h, floor=None):
        """{content key: factor} for the images the soft budgets say to reduce.

        `images` maps a content key to {"img": the crop, "rects": [(x0, y0, x1, y1), ...],
        "resizable": bool}. Two passes: each resizable image above `image_px` gets the smallest
        step that brings it under (or the largest the fidelity floor allows); then, in page order,
        every viewport-high window whose images add up to more than `view_px` sent pixels has its
        largest reducible contributor stepped once more until it fits or nothing can step. A window
        starts at the top of some image; the images one window touches are counted at their sent
        size whatever part of them it shows. The result depends on the page's images only (not on
        the scroll position), so it is the same on every visit of the page. `floor` gives factors
        already decided (reductions an image needs to be admitted at all): they count as made."""
        cfg = self.cfg
        floor = floor or {}
        if not (self.active and cfg.performance):
            return dict(floor)
        cur = {k: floor.get(k, 1.0) for k in images}
        order = sorted(images, key=lambda k: -(images[k]["img"].width * images[k]["img"].height))

        def sent(k, f=None):
            im = images[k]["img"]
            rw, rh = reduced_size(im.width, im.height, cur[k] if f is None else f)
            return rw * rh

        for k in order:
            e = images[k]
            if not e["resizable"]:
                continue
            w, h = e["img"].size
            if w * h <= cfg.image_px or cur[k] > 1.0:
                continue
            want = next((f for f, (rw, rh) in ladder_for(w, h) if rw * rh <= cfg.image_px), LADDER[-1])
            cur[k] = self.largest_ok(k, e["img"], want)
        rects = sorted(((r, k) for k, e in images.items() for r in e["rects"]), key=lambda t: (t[0][1], t[0][0]))
        windows = []                    # the images each window touches, computed once
        for top in sorted({r[1] for r, _ in rects}):
            bottom = top + view_h
            windows.append([k for r, k in rects if r[1] < bottom and r[3] > top])
        # Reductions only lower a window's sum: a window once under its target stays under it, so
        # later passes revisit only the windows still over it (an earlier unmet window may become
        # reachable after a later window reduced an image they share).
        pending = list(range(len(windows)))
        while pending:
            again, changed = [], False
            for wi in pending:
                inside = windows[wi]
                if sum(sent(k) for k in inside) <= cfg.view_px:
                    continue
                before = dict(cur)             # a window that cannot be brought under budget is left as it was:
                while sum(sent(k) for k in inside) > cfg.view_px:     # reducing part of it would cost quality for nothing
                    cands = []
                    for k in dict.fromkeys(inside):
                        if not images[k]["resizable"]:
                            continue
                        steps = [f for f, _ in ladder_for(*images[k]["img"].size) if f > cur[k]]
                        f = self.first_passing(k, images[k]["img"], steps)
                        if f is not None:
                            cands.append((sent(k), k, f))
                    if not cands:
                        break
                    _, k, f = max(cands, key=lambda t: (t[0], repr(t[1])))
                    cur[k] = f
                if sum(sent(k) for k in inside) > cfg.view_px:
                    cur = before
                    again.append(wi)
                else:
                    changed = changed or cur != before
            if not changed:
                self.stats["unmet_view"] += len(again)
                break
            pending = again
        return {k: f for k, f in cur.items() if f > 1.0}
