"""Image candidates for protocol 0.4 (C2g g1): the server encoding policy of docs/IMAGES.md §11
(sections 1-3) and the per-form eligibility of D-137 (U2).

Pure functions of their inputs: no session state, no sockets, no Chromium. The pressure rule
and the planner (§11.4-§11.5) are in `imgplan`. The candidate store, the capture limits and the
execution context belong to the session integration (C2g g3; docs/c2/C2G-SERVER-MIGRATION.md
§12, U6-U7).

Inputs:
- a pixel image: an 8-bit RGB Pillow image (the screenshot crop, kept at full 8-bit fidelity:
  JPEG is encoded from it, never from the session format);
- a mask: its packed bytes in MASK1 or MASK2 (PROTOCOL.md §9.9.1), rows top first.

Forms (PROTOCOL.md §4.4-§4.6):
- RAW: the exact session-format bytes (always);
- L: one zlib stream of those bytes, level 6 (feature 11);
- J: baseline JPEG of the RGB source, 4:2:0 at q(S), greyscale when R = G = B everywhere
  (feature 12; pixel images only; width <= 4096; height <= 65 500, D-133 I2); checked with the
  §4.6.1 walker and dropped if it fails;
- M: for masks, one zlib stream at level 9 (feature 11). Masks are never JPEG.

Stored forms (D-137 U7): when L (or M) is made, the RAW bytes are not kept: RAW is recovered from
it with zlib.decompress when chosen. `Candidate.sizes` always lists every form made, so the
preference and the records do not depend on which bytes are still stored; `prune()` drops the
bytes of forms that cannot be chosen under the session's limits.
"""
import io
import time
import zlib
from dataclasses import dataclass, field

from .ref04 import IMG, P

RAW, DEFLATE, JPEG = IMG.RAW, IMG.DEFLATE, IMG.JPEG
PAL8, RGB555, RGB565, RGB888, MASK1, MASK2 = P.PAL8, P.RGB555, P.RGB565, P.RGB888, P.MASK1, P.MASK2
PIXEL_FORMATS = (PAL8, RGB555, RGB565, RGB888)
MASK_FORMATS = (MASK1, MASK2)

JPEG_MAX_WIDTH = IMG.JPEG_MAX_WIDTH      # §4.4
JPEG_MAX_HEIGHT = 65500                  # D-133 I2: decoder restriction, not a protocol limit
L_LEVEL, M_LEVEL = 6, 9                  # IMAGES.md §11.1, §11.2
# q(S): the largest decoded size of each step (inclusive) and its quality; above: the low step
Q_STEPS = ((64 * 1024, 85), (256 * 1024, 70), (512 * 1024, 50), (1024 * 1024, 30))
Q_LOW_DEFAULT, Q_LOW_RANGE = 18, (15, 20)
K_DEFAULT, K_PAL8 = 2, 4                 # §11.3: L if L <= k x J
# Pillow's subsampling argument for each mode (the policy uses 4:2:0; the others are for tests
# and the fidelity study)
SUBSAMPLING = {"4:4:4": 0, "4:2:2": 1, "4:2:0": 2}
# Log-only decode-time estimates (D6 P0), microseconds per decoded pixel of a 4:2:0 JPEG to RGB555
# with the production decoder settings (s2) on the Pentium MMX 233, from the 640 x 480 measurements
# of docs/d/D5-DECODER.md section 3 (89.0 ms with MMX, 175.0 ms scalar). They scale linearly with
# the pixel count, which is a model, not a guarantee; no decision uses them.
EST_J_US_PER_PX = {"mmx": 89.0 * 1000 / 307200, "scalar": 175.0 * 1000 / 307200}


class EncodeError(Exception):
    """Bad input to the encoder (a caller error, never a property of the pixels)."""


def stride(width, fmt):
    return P.image_stride(width, fmt)


def decoded_size(width, height, fmt):
    return stride(width, fmt) * height


def quality(s, q_low=Q_LOW_DEFAULT):
    """q(S), IMAGES.md §11.2."""
    for top, q in Q_STEPS:
        if s <= top:
            return q
    return q_low


def saves(size, s):
    """True when a form of `size` bytes saves at least 10 % of S (IMAGES.md §11.3)."""
    return size * 10 <= s * 9


@dataclass(frozen=True)
class Policy:
    """What the session fixes at HELLO: the session format, its palette (PAL8), the enabled
    codecs (features 11 and 12) and the low quality step."""
    fmt: int
    palette: tuple = ()
    deflate: bool = False
    jpeg: bool = False
    q_low: int = Q_LOW_DEFAULT

    def __post_init__(self):
        if self.fmt not in PIXEL_FORMATS:
            raise EncodeError(f"session format {self.fmt} is not a pixel format")
        if self.fmt == PAL8 and not self.palette:
            raise EncodeError("PAL8 needs the session palette")
        if not Q_LOW_RANGE[0] <= self.q_low <= Q_LOW_RANGE[1]:
            raise EncodeError(f"low quality step {self.q_low} outside {Q_LOW_RANGE}")

    @property
    def k(self):
        return K_PAL8 if self.fmt == PAL8 else K_DEFAULT


@dataclass(frozen=True)
class Limits:
    """The per-image limits of LIMITS (PROTOCOL.md §5.6) that decide eligibility."""
    max_encoded: int
    max_decoded: int


@dataclass
class Candidate:
    """The forms of one image for one session format. `forms` maps a codec to its bytes; RAW is
    always present. `s` is decoded_size (stride x height in the image's format)."""
    kind: str                       # "pixel" or "mask"
    width: int
    height: int
    fmt: int
    s: int
    forms: dict                     # codec -> bytes still stored
    k: int = K_DEFAULT
    q: int = 0                      # J's quality, 0 when no J was attempted
    grey: bool = False              # J is greyscale (Nf = 1)
    j_note: str = ""                # why there is no J ("" when there is one or none was due)
    chroma: dict = None             # colour-spread statistics of the source (log only, D6 P0)
    encode_ms: float = 0.0
    record: dict = field(default_factory=dict)
    sizes: dict = None              # codec -> encoded size of every form made (default: forms)
    resized: dict = None            # D6.2, log only: {"factor", "orig", "ssim", "why"} of a reduced crop

    def __post_init__(self):
        if self.sizes is None:
            self.sizes = {codec: len(data) for codec, data in self.forms.items()}

    @property
    def decoded_cost(self):
        return 64 + self.s

    @property
    def stored_bytes(self):
        return sum(len(d) for d in self.forms.values())

    def size(self, codec):
        return self.sizes[codec]

    def data(self, codec):
        """The bytes of a form: stored, or RAW recovered from L (or M)."""
        if codec in self.forms:
            return self.forms[codec]
        if codec == RAW and RAW in self.sizes and DEFLATE in self.forms:
            raw = zlib.decompress(self.forms[DEFLATE])
            if len(raw) != self.s:
                raise EncodeError(f"RAW recovered with {len(raw)} bytes, expected {self.s}")
            return raw
        raise EncodeError(f"form {codec} not stored (sizes {self.sizes}, stored {sorted(self.forms)})")

    def eligible(self, limits):
        """{codec: encoded_size} of the forms the client accepts (D-137 U2; PROTOCOL.md
        §9.4.2): every form within max_encoded; DEFLATE and JPEG also need decoded_cost <=
        max_decoded."""
        out = {}
        for codec, size in self.sizes.items():
            if size > limits.max_encoded:
                continue
            if codec != RAW and self.decoded_cost > limits.max_decoded:
                continue
            out[codec] = size
        return out

    def preference(self, limits):
        """(form, reason): the preferred form (IMAGES.md section 11.3), or None when no form is
        eligible (TOO_LARGE), with a short statement of the rule that decided it."""
        el = self.eligible(limits)
        if not el:
            return None, "no eligible form"
        if self.kind == "mask":
            first, why = (DEFLATE, "mask: lossless") if DEFLATE in el else (None, "mask: RAW only")
        elif DEFLATE in el and JPEG in el:
            if el[DEFLATE] <= self.k * el[JPEG]:
                first, why = DEFLATE, f"L <= {self.k} x J"
            else:
                first, why = JPEG, f"L > {self.k} x J"
        elif DEFLATE in el:
            first, why = DEFLATE, "no J eligible"
        elif JPEG in el:
            first, why = JPEG, "no L eligible"
        else:
            first, why = None, "no codec eligible"
        if first is None:
            return RAW, why
        if not saves(el[first], self.s) and RAW in el:
            return RAW, why + "; saving under 10 %"
        return first, why

    def preferred(self, limits):
        """The preferred form (IMAGES.md section 11.3), or None when no form is eligible."""
        return self.preference(limits)[0]

    def pressure_form(self, limits):
        """The form under the pressure rule (IMAGES.md §11.4): an image with an eligible J
        switches to the smaller of L and J; masks and images without J keep their preference.
        The switch never moves to a form larger than the preferred one (that happens only when
        the preference is RAW and every codec form is larger, as for tiny images); ties keep the
        preference, then prefer L."""
        pref = self.preferred(limits)
        if pref is None or self.kind == "mask":
            return pref
        el = self.eligible(limits)
        if JPEG not in el:
            return pref
        best = pref
        for codec in (DEFLATE, JPEG):
            if codec in el and el[codec] < el[best]:
                best = codec
        return best


def pack(img, fmt, palette=()):
    """The bytes of an 8-bit RGB Pillow image in a pixel format (PROTOCOL.md §4.2): rows top to
    bottom, padded to 4 bytes. PAL8: the nearest palette entry by squared distance, the first on
    ties (the same rule as `swcore.session.encode_pixels` and `browsing.convert.pack`)."""
    import numpy as np
    if img.mode != "RGB":
        raise EncodeError(f"pixel source must be mode RGB, not {img.mode}")
    w, h = img.size
    a = np.asarray(img, dtype=np.int32)
    if fmt == PAL8:
        flat = a.reshape(-1, 3)
        uniq, inv = np.unique(flat, axis=0, return_inverse=True)
        pal = np.asarray(palette, dtype=np.int32).reshape(-1, 3)
        best = np.empty(len(uniq), dtype=np.uint8)
        for i in range(0, len(uniq), 4096):
            d = ((uniq[i:i + 4096, None, :] - pal[None, :, :]) ** 2).sum(axis=2)
            best[i:i + 4096] = d.argmin(axis=1)
        rows = best[inv.reshape(-1)].reshape(h, w)
    elif fmt in (RGB555, RGB565):
        r, g, b = a[..., 0], a[..., 1], a[..., 2]
        if fmt == RGB555:
            v = (r >> 3) << 10 | (g >> 3) << 5 | (b >> 3)
        else:
            v = (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)
        rows = v.astype("<u2").view(np.uint8).reshape(h, w * 2)
    elif fmt == RGB888:
        rows = a.astype(np.uint8)[..., ::-1].reshape(h, w * 3)
    else:
        raise EncodeError(f"format {fmt} is not a pixel format")
    pad = stride(w, fmt) - rows.shape[1]
    if pad:
        rows = np.concatenate([rows, np.zeros((h, pad), dtype=np.uint8)], axis=1)
    return np.ascontiguousarray(rows).tobytes()


def achromatic(img):
    """True when R = G = B in every pixel (D-133: greyscale JPEG)."""
    import numpy as np
    a = np.asarray(img)
    return bool((a[..., 0] == a[..., 1]).all() and (a[..., 1] == a[..., 2]).all())


def chroma_stats(img):
    """Log-only colour-spread statistics of an 8-bit RGB image (D6 P0), where the spread of a
    pixel is max(R, G, B) - min(R, G, B): `max` and `p999` (the smallest spread that covers 99.9 %
    of the pixels), `nonzero` (the fraction of pixels with a spread above 0) and `grey` (R = G = B
    everywhere, the test of `achromatic`). Decisions use `achromatic`, never these figures."""
    import numpy as np
    a = np.asarray(img)
    spread = a.max(axis=2) - a.min(axis=2)
    hist = np.bincount(spread.ravel(), minlength=256)
    n = int(hist.sum())
    cum = np.cumsum(hist)
    p999 = int(np.searchsorted(cum, 0.999 * n, side="left"))
    mx = int(np.flatnonzero(hist)[-1]) if n else 0
    return {"max": mx, "p999": p999, "nonzero": round(float(1.0 - hist[0] / n), 4) if n else 0.0,
            "grey": mx == 0}


def est_jpeg_ms(width, height):
    """Estimated P233 decode time of a width x height JPEG to RGB555, in ms, with the MMX
    routines and scalar (log only; see EST_J_US_PER_PX)."""
    px = width * height
    return {k: round(px * v / 1000, 1) for k, v in EST_J_US_PER_PX.items()}


def encode_jpeg(img, q, mode="4:2:0", grey=False):
    """Baseline sequential JPEG of an RGB image (PROTOCOL.md §4.6.1): Huffman, 8-bit, no
    progressive or optimized coding, no restart interval, no EXIF or ICC data. `grey` encodes
    one component (Nf = 1) from the R channel, which equals G and B in an achromatic image."""
    out = io.BytesIO()
    if grey:
        img.getchannel("R").save(out, format="JPEG", quality=q, optimize=False,
                                 progressive=False)
    else:
        img.save(out, format="JPEG", quality=q, subsampling=SUBSAMPLING[mode],
                 optimize=False, progressive=False)
    return out.getvalue()


def jpeg_problems(data, width, height):
    """The §4.6.1 structure problems of a JPEG stream (empty when it conforms)."""
    summary, problems = IMG.jpeg_structure(data, width, height)
    if summary is None and not problems:
        problems = ["JPEG structure not recognised"]
    return problems


def hopeless(width, height, fmt, limits):
    """True when no form of an image of this size can be eligible (D-137 U2): RAW needs
    S <= max_encoded, every codec needs decoded_cost <= max_decoded. Such an image is TOO_LARGE
    whatever its pixels, so it is neither captured nor encoded."""
    s = decoded_size(width, height, fmt)
    return s > limits.max_encoded and 64 + s > limits.max_decoded


def pixel_candidate(img, policy, limits=None):
    """The candidate forms of a pixel image for the session (IMAGES.md §11.2), made in the
    order of D-137 U7: J from the RGB source, then F (the session-format bytes), then L from F;
    F is not kept when L is. With `limits`, codec forms are not made when decoded_cost exceeds
    max_decoded (they could not be eligible)."""
    t0 = time.perf_counter()
    if img.mode != "RGB":
        raise EncodeError(f"pixel source must be mode RGB, not {img.mode}")
    w, h = img.size
    if w < 1 or h < 1:
        raise EncodeError("empty image")
    fmt = policy.fmt
    s = decoded_size(w, h, fmt)
    codecs = limits is None or 64 + s <= limits.max_decoded
    forms, sizes = {}, {}
    q, grey, note = 0, False, ""
    if policy.jpeg and not codecs:
        note = "decoded_cost above max_decoded"
    elif policy.jpeg:
        if w > JPEG_MAX_WIDTH:
            note = f"width {w} above {JPEG_MAX_WIDTH}"
        elif h > JPEG_MAX_HEIGHT:
            note = f"height {h} above {JPEG_MAX_HEIGHT} (D-133 I2)"
        else:
            q, grey = quality(s, policy.q_low), achromatic(img)
            j = encode_jpeg(img, q, grey=grey)
            bad = jpeg_problems(j, w, h)
            if bad:
                note = "J dropped: " + "; ".join(bad)
            elif len(j) < IMG.JPEG_MIN_SIZE:
                note = f"J dropped: {len(j)} bytes below {IMG.JPEG_MIN_SIZE}"
            else:
                forms[JPEG] = j
            del j
    raw = pack(img, fmt, policy.palette)
    assert len(raw) == s
    sizes[RAW] = s
    if policy.deflate and codecs:
        forms[DEFLATE] = zlib.compress(raw, L_LEVEL)
    else:
        forms[RAW] = raw
    del raw
    sizes.update((codec, len(data)) for codec, data in forms.items())
    c = Candidate("pixel", w, h, fmt, s, forms, k=policy.k, q=q, grey=grey, j_note=note,
                  chroma=chroma_stats(img), sizes=sizes)
    c.encode_ms = (time.perf_counter() - t0) * 1000
    return c


def mask_candidate(width, height, fmt, data, policy, limits=None):
    """The candidate forms of a coverage mask (IMAGES.md §11.1): RAW, and M (DEFLATE level 9)
    when DEFLATE is enabled (then RAW is recovered from M). Never JPEG."""
    t0 = time.perf_counter()
    if fmt not in MASK_FORMATS:
        raise EncodeError(f"format {fmt} is not a mask format")
    if width < 1 or height < 1:
        raise EncodeError("empty mask")
    data = bytes(data)
    if len(data) != decoded_size(width, height, fmt):
        raise EncodeError(f"mask of {len(data)} bytes, expected {decoded_size(width, height, fmt)}")
    s = len(data)
    if policy.deflate and (limits is None or 64 + s <= limits.max_decoded):
        forms = {DEFLATE: zlib.compress(data, M_LEVEL)}
    else:
        forms = {RAW: data}
    sizes = {RAW: s}
    sizes.update((codec, len(d)) for codec, d in forms.items())
    c = Candidate("mask", width, height, fmt, s, forms, sizes=sizes)
    c.encode_ms = (time.perf_counter() - t0) * 1000
    return c


def prune(c, limits):
    """Drops the stored bytes of forms the session can never choose (D-137 U7): J's when J is
    not eligible; L's when J is eligible, L > k x J and J saves at least 10 % of S (the
    preference and the pressure rule then always choose J). Sizes are kept. Returns the bytes
    dropped."""
    before = c.stored_bytes
    el = c.eligible(limits)
    if JPEG in c.forms and JPEG not in el:
        del c.forms[JPEG]
    if (DEFLATE in c.forms and JPEG in el and c.kind == "pixel"
            and c.sizes[DEFLATE] > c.k * el[JPEG] and saves(el[JPEG], c.s)):
        del c.forms[DEFLATE]
    return before - c.stored_bytes


def record(c, limits, chosen=None, reason=""):
    """The per-image record (C2g plan section 5.4; logged by the session). The fields after
    `encode_ms` are log-only (D6 P0): the selection rule, the decoded cost, the pixel count, the
    source's colour-spread statistics and the estimated P233 JPEG decode time."""
    pref, why = c.preference(limits)
    return {"kind": c.kind, "w": c.width, "h": c.height, "fmt": c.fmt, "s": c.s,
            "raw": c.s, "l": c.sizes.get(DEFLATE), "j": c.sizes.get(JPEG),
            "q": c.q, "sampling": ("grey" if c.grey else "4:2:0") if JPEG in c.sizes else "",
            "j_note": c.j_note, "preferred": pref, "chosen": chosen,
            "reason": reason, "encode_ms": round(c.encode_ms, 3),
            "why": why, "decoded_cost": c.decoded_cost, "px": c.width * c.height, "k": c.k,
            "eligible": sorted(c.eligible(limits)), "chroma": c.chroma,
            "est_j_ms": est_jpeg_ms(c.width, c.height) if c.kind == "pixel" else None,
            "resized": c.resized}
