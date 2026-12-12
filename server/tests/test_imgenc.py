"""C2g g1: the image encoder (swcore.imgenc), IMAGES.md §11.1-§11.3 and D-137 (U2).

No Chromium, sockets or hardware. Run from server/:
../.venv/bin/python -m unittest tests.test_imgenc
"""
import io
import os
import random
import sys
import unittest
import zlib
from unittest import mock

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

from swcore import imgenc as E  # noqa: E402
from swcore.ref04 import IMG, P  # noqa: E402

PAL = tuple((r, g, b) for r in (0, 85, 170, 255) for g in (0, 85, 170, 255) for b in (0, 85, 170, 255))


def photo(w, h, seed=1):
    """Deterministic photograph-like content: smooth gradients plus mild noise."""
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:h, 0:w].astype(np.float64)
    r = 128 + 100 * np.sin(x / 17.0 + seed) * np.cos(y / 23.0)
    g = 128 + 90 * np.sin((x + y) / 31.0)
    b = 128 + 80 * np.cos(x / 11.0 - y / 29.0)
    a = np.stack([r, g, b], axis=-1) + rng.normal(0, 6, (h, w, 3))
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGB")


def flat(w, h, colour=(200, 30, 60)):
    return Image.new("RGB", (w, h), colour)


def grey_img(w, h):
    v = (np.add.outer(np.arange(h), np.arange(w)) % 256).astype(np.uint8)
    return Image.fromarray(np.stack([v, v, v], axis=-1), "RGB")


def walker(data, w, h):
    return IMG.jpeg_structure(data, w, h)


def cand(kind, s, sizes, k=2):
    """A candidate with forms of the given sizes (codec -> size) for the preference rules."""
    forms = {c: bytes(n) for c, n in sizes.items()}
    forms.setdefault(E.RAW, bytes(s))
    return E.Candidate(kind, 1, 1, E.RGB555, s, forms, k=k)


BIG = E.Limits(max_encoded=1 << 30, max_decoded=1 << 30)


class Pack(unittest.TestCase):
    def test_same_as_existing_packers(self):
        from swcore.session import encode_pixels
        from browsing.convert import pack as convert_pack
        rnd = random.Random(7)
        pal = list(PAL) + [PAL[5]]                 # a duplicate entry: ties go to the first
        for fmt in E.PIXEL_FORMATS:
            for w, h in ((1, 1), (3, 2), (17, 5)):
                img = Image.new("RGB", (w, h))
                img.putdata([(rnd.randrange(256), rnd.randrange(256), rnd.randrange(256))
                             for _ in range(w * h)])
                got = E.pack(img, fmt, pal)
                self.assertEqual(got, encode_pixels(w, h, lambda x, y: img.getpixel((x, y)), fmt, pal))
                self.assertEqual(got, convert_pack(img, fmt, pal))
                self.assertEqual(len(got), E.decoded_size(w, h, fmt))

    def test_rejects_non_rgb(self):
        with self.assertRaises(E.EncodeError):
            E.pack(Image.new("L", (2, 2)), E.RGB555)


class Quality(unittest.TestCase):
    def test_steps(self):
        K = 1024
        for s, q in ((1, 85), (64 * K, 85), (64 * K + 1, 70), (256 * K, 70), (256 * K + 1, 50),
                     (512 * K, 50), (512 * K + 1, 30), (1024 * K, 30), (1024 * K + 1, 18)):
            self.assertEqual(E.quality(s), q, s)
        self.assertEqual(E.quality(1 << 30, 15), 15)
        self.assertEqual(E.quality(1 << 30, 20), 20)

    def test_low_step_range(self):
        for q in (15, 18, 20):
            E.Policy(E.RGB555, q_low=q)
        for q in (14, 21):
            with self.assertRaises(E.EncodeError):
                E.Policy(E.RGB555, q_low=q)

    def test_steps_through_candidates(self):
        pol = E.Policy(E.RGB555, jpeg=True)
        # RGB555: 2 bytes per pixel, rows already multiples of 4 bytes for even widths
        for (w, h), q in (((128, 256), 85), ((128, 257), 70), ((256, 512), 70), ((256, 513), 50),
                          ((512, 512), 50), ((512, 513), 30), ((512, 1024), 30),
                          ((512, 1025), 18)):
            c = E.pixel_candidate(photo(w, h), pol)
            self.assertEqual(c.q, q, (w, h, c.s))
            self.assertIn(E.JPEG, c.forms)


class Jpeg(unittest.TestCase):
    def test_sampling_modes_conform(self):
        img = photo(37, 23)
        for mode in ("4:4:4", "4:2:2", "4:2:0"):
            for q in (15, 18, 30, 50, 70, 85):
                data = E.encode_jpeg(img, q, mode)
                summary, problems = walker(data, 37, 23)
                self.assertEqual(problems, [], (mode, q))
                self.assertEqual(summary["colour"], "YCbCr " + mode)
                self.assertEqual(summary["nf"], 3)

    def test_greyscale_only_when_achromatic(self):
        pol = E.Policy(E.RGB555, jpeg=True)
        g = grey_img(40, 30)
        c = E.pixel_candidate(g, pol)
        self.assertTrue(c.grey)
        self.assertEqual(walker(c.forms[E.JPEG], 40, 30)[0]["colour"], "grey")
        # one pixel with R != G is enough to keep colour
        a = np.asarray(g).copy()
        a[29, 39, 0] ^= 1
        c2 = E.pixel_candidate(Image.fromarray(a, "RGB"), pol)
        self.assertFalse(c2.grey)
        self.assertEqual(walker(c2.forms[E.JPEG], 40, 30)[0]["colour"], "YCbCr 4:2:0")

    def test_grey_decodes_to_equal_channels(self):
        data = E.encode_jpeg(grey_img(16, 16), 85, grey=True)
        out = Image.open(io.BytesIO(data))
        self.assertEqual(out.mode, "L")

    def test_from_rgb_source(self):
        """J is encoded from the 8-bit source, never from the session format."""
        img = photo(64, 48)
        for fmt in E.PIXEL_FORMATS:
            c = E.pixel_candidate(img, E.Policy(fmt, PAL, jpeg=True))
            self.assertEqual(c.forms[E.JPEG], E.encode_jpeg(img, c.q))
            # decoded_size is the session format's, not RGB's
            self.assertEqual(c.s, E.decoded_size(64, 48, fmt))

    def test_fidelity_sanity(self):
        img = photo(96, 64)
        c = E.pixel_candidate(img, E.Policy(E.RGB888, jpeg=True))
        self.assertEqual(c.q, 85)
        dec = np.asarray(Image.open(io.BytesIO(c.forms[E.JPEG])).convert("RGB"), dtype=np.int32)
        err = np.abs(dec - np.asarray(img, dtype=np.int32)).mean()
        self.assertLess(err, 6.0)

    def test_width_and_height_limits(self):
        pol = E.Policy(E.RGB555, deflate=True, jpeg=True)
        c = E.pixel_candidate(flat(4096, 2), pol)
        self.assertIn(E.JPEG, c.forms)
        c = E.pixel_candidate(flat(4097, 2), pol)
        self.assertNotIn(E.JPEG, c.forms)
        self.assertIn("4096", c.j_note)
        self.assertIn(E.DEFLATE, c.forms)
        c = E.pixel_candidate(flat(1, 65500), pol)
        self.assertIn(E.JPEG, c.forms)
        c = E.pixel_candidate(flat(1, 65501), pol)
        self.assertNotIn(E.JPEG, c.forms)
        self.assertIn("I2", c.j_note)

    def test_small_and_odd_sizes(self):
        pol = E.Policy(E.RGB565, deflate=True, jpeg=True)
        for w, h in ((1, 1), (2, 1), (1, 2), (7, 3), (9, 17), (15, 16), (17, 15)):
            c = E.pixel_candidate(photo(w, h), pol)
            self.assertIn(E.JPEG, c.forms, (w, h))
            self.assertEqual(walker(c.forms[E.JPEG], w, h)[1], [])
            self.assertGreaterEqual(len(c.forms[E.JPEG]), IMG.JPEG_MIN_SIZE)

    def test_walker_failure_falls_back(self):
        pol = E.Policy(E.RGB555, deflate=True, jpeg=True)
        bad = b"\xff\xd8\xff\xdd\x00\x04\x00\x10" + bytes(200) + b"\xff\xd9"   # DRI: not allowed
        with mock.patch.object(E, "encode_jpeg", return_value=bad):
            c = E.pixel_candidate(photo(32, 32), pol)
        self.assertNotIn(E.JPEG, c.forms)
        self.assertTrue(c.j_note.startswith("J dropped"))
        self.assertIn(c.preferred(BIG), (E.DEFLATE, E.RAW))


class Forms(unittest.TestCase):
    def test_feature_sets(self):
        img = photo(40, 40)
        for deflate, jpeg, want in ((False, False, {E.RAW}), (True, False, {E.RAW, E.DEFLATE}),
                                    (False, True, {E.RAW, E.JPEG}),
                                    (True, True, {E.RAW, E.DEFLATE, E.JPEG})):
            c = E.pixel_candidate(img, E.Policy(E.RGB555, deflate=deflate, jpeg=jpeg))
            self.assertEqual(set(c.sizes), want)
            # D-137 U7: RAW is not stored when L is; it is recovered from L
            self.assertEqual(E.RAW in c.forms, not deflate)
            self.assertEqual(c.data(E.RAW), E.pack(img, E.RGB555))
        c = E.pixel_candidate(img, E.Policy(E.RGB555))
        self.assertEqual(c.preferred(BIG), E.RAW)

    def test_deflate_is_one_zlib_stream_of_the_raw_bytes(self):
        for fmt in E.PIXEL_FORMATS:
            c = E.pixel_candidate(photo(33, 21), E.Policy(fmt, PAL, deflate=True))
            data = c.forms[E.DEFLATE]
            self.assertEqual(IMG.deflate_header_problems(data), [])
            self.assertEqual(zlib.decompress(data), E.pack(photo(33, 21), fmt, PAL))
            self.assertEqual(c.data(E.RAW), zlib.decompress(data))
            self.assertEqual(data[1] >> 6, 2)          # FLEVEL 2: level 6

    def test_masks_lossless_never_jpeg(self):
        pol = E.Policy(E.RGB555, deflate=True, jpeg=True)
        for fmt, w in ((E.MASK1, 37), (E.MASK2, 37)):
            n = E.decoded_size(w, 20, fmt)
            data = bytes((i * 7) & 0xFF if i % 9 == 0 else 0 for i in range(n))
            c = E.mask_candidate(w, 20, fmt, data, pol)
            self.assertEqual(set(c.sizes), {E.RAW, E.DEFLATE})
            self.assertEqual(set(c.forms), {E.DEFLATE})
            self.assertEqual(zlib.decompress(c.forms[E.DEFLATE]), data)
            self.assertEqual(c.data(E.RAW), data)
            self.assertEqual(c.forms[E.DEFLATE][1] >> 6, 3)    # FLEVEL 3: level 9
            self.assertEqual(c.preferred(BIG), E.DEFLATE)
            self.assertEqual(c.pressure_form(BIG), E.DEFLATE)
        c = E.mask_candidate(8, 1, E.MASK1, bytes(4), E.Policy(E.RGB555, jpeg=True))
        self.assertEqual(set(c.forms), {E.RAW})

    def test_mask_input_errors(self):
        pol = E.Policy(E.RGB555, deflate=True)
        with self.assertRaises(E.EncodeError):
            E.mask_candidate(8, 2, E.MASK1, bytes(4), pol)        # needs 8 bytes
        with self.assertRaises(E.EncodeError):
            E.mask_candidate(8, 1, E.RGB555, bytes(16), pol)
        with self.assertRaises(E.EncodeError):
            E.mask_candidate(0, 1, E.MASK1, b"", pol)

    def test_policy_errors(self):
        with self.assertRaises(E.EncodeError):
            E.Policy(E.PAL8)                       # no palette
        with self.assertRaises(E.EncodeError):
            E.Policy(E.MASK1)
        with self.assertRaises(E.EncodeError):
            E.pixel_candidate(Image.new("RGBA", (2, 2)), E.Policy(E.RGB555))

    def test_deterministic(self):
        img = photo(70, 50, seed=3)
        for fmt in E.PIXEL_FORMATS:
            pol = E.Policy(fmt, PAL, deflate=True, jpeg=True)
            a, b = E.pixel_candidate(img, pol), E.pixel_candidate(img.copy(), pol)
            self.assertEqual(a.forms, b.forms)
            self.assertEqual(a.preferred(BIG), b.preferred(BIG))

    def test_pal8_k(self):
        self.assertEqual(E.Policy(E.PAL8, PAL).k, 4)
        self.assertEqual(E.Policy(E.RGB555).k, 2)
        c = E.pixel_candidate(photo(16, 16), E.Policy(E.PAL8, PAL, deflate=True, jpeg=True))
        self.assertEqual(c.k, 4)


class Preference(unittest.TestCase):
    """IMAGES.md §11.3 on candidates of known sizes."""

    def test_l_versus_k_times_j(self):
        s = 10000
        self.assertEqual(cand("pixel", s, {E.DEFLATE: 2000, E.JPEG: 1000}).preferred(BIG), E.DEFLATE)
        self.assertEqual(cand("pixel", s, {E.DEFLATE: 2001, E.JPEG: 1000}).preferred(BIG), E.JPEG)
        self.assertEqual(cand("pixel", s, {E.DEFLATE: 4000, E.JPEG: 1000}, k=4).preferred(BIG),
                         E.DEFLATE)
        self.assertEqual(cand("pixel", s, {E.DEFLATE: 4001, E.JPEG: 1000}, k=4).preferred(BIG),
                         E.JPEG)

    def test_ten_percent_rule(self):
        s = 10000
        self.assertEqual(cand("pixel", s, {E.DEFLATE: 9000}).preferred(BIG), E.DEFLATE)
        self.assertEqual(cand("pixel", s, {E.DEFLATE: 9001}).preferred(BIG), E.RAW)
        self.assertEqual(cand("pixel", s, {E.JPEG: 9001}).preferred(BIG), E.RAW)
        self.assertEqual(cand("mask", s, {E.DEFLATE: 9001}).preferred(BIG), E.RAW)
        # L preferred (L <= 2J) but saving too little: RAW, even though J would save more
        self.assertEqual(cand("pixel", s, {E.DEFLATE: 9500, E.JPEG: 5000}).preferred(BIG), E.RAW)

    def test_eligibility(self):
        s = 10000                                   # decoded_cost 10064
        c = cand("pixel", s, {E.DEFLATE: 3000, E.JPEG: 1000})
        self.assertEqual(c.eligible(E.Limits(10000, 10064)), {E.RAW: s, E.DEFLATE: 3000, E.JPEG: 1000})
        # max_decoded below decoded_cost: only RAW (U2)
        self.assertEqual(c.eligible(E.Limits(10000, 10063)), {E.RAW: s})
        self.assertEqual(c.preferred(E.Limits(10000, 10063)), E.RAW)
        # RAW above max_encoded, codecs within
        self.assertEqual(c.eligible(E.Limits(9999, 10064)), {E.DEFLATE: 3000, E.JPEG: 1000})
        # J only
        self.assertEqual(c.preferred(E.Limits(2999, 10064)), E.JPEG)
        # nothing eligible: TOO_LARGE
        self.assertIsNone(c.preferred(E.Limits(999, 10064)))
        self.assertIsNone(c.preferred(E.Limits(9999, 10063)))
        self.assertIsNone(c.pressure_form(E.Limits(9999, 10063)))
        # zero budget
        self.assertIsNone(c.preferred(E.Limits(0, 0)))
        # a form that saves too little, but RAW is not eligible: the form stays
        c = cand("pixel", s, {E.DEFLATE: 9500})
        self.assertEqual(c.preferred(E.Limits(9999, 1 << 20)), E.DEFLATE)

    def test_pressure_form(self):
        s = 10000
        self.assertEqual(cand("pixel", s, {E.DEFLATE: 1500, E.JPEG: 1000}).pressure_form(BIG), E.JPEG)
        self.assertEqual(cand("pixel", s, {E.DEFLATE: 900, E.JPEG: 1000}).pressure_form(BIG), E.DEFLATE)
        self.assertEqual(cand("pixel", s, {E.DEFLATE: 1000, E.JPEG: 1000}).pressure_form(BIG), E.DEFLATE)
        # preference RAW (L saves too little), J smaller: the switch takes J
        self.assertEqual(cand("pixel", s, {E.DEFLATE: 9500, E.JPEG: 5000}).pressure_form(BIG), E.JPEG)
        # no J: no switch
        self.assertEqual(cand("pixel", s, {E.DEFLATE: 9500}).pressure_form(BIG), E.RAW)
        # every codec form larger than RAW (tiny images): stays RAW
        self.assertEqual(cand("pixel", 4, {E.DEFLATE: 12, E.JPEG: 150}).pressure_form(BIG), E.RAW)
        # J not eligible: no switch
        c = cand("pixel", s, {E.DEFLATE: 3000, E.JPEG: 1000})
        self.assertEqual(c.pressure_form(E.Limits(2999, 1 << 20)), E.JPEG)
        self.assertEqual(c.pressure_form(E.Limits(999, 1 << 20)), None)

    def test_record(self):
        c = E.pixel_candidate(photo(32, 16), E.Policy(E.RGB555, deflate=True, jpeg=True))
        r = E.record(c, BIG, chosen=E.JPEG, reason="preference")
        self.assertEqual((r["w"], r["h"], r["s"], r["raw"]), (32, 16, 1024, 1024))
        self.assertEqual(r["l"], len(c.forms[E.DEFLATE]))
        self.assertEqual(r["j"], len(c.forms[E.JPEG]))
        self.assertEqual((r["q"], r["sampling"]), (85, "4:2:0"))
        self.assertEqual(r["preferred"], c.preferred(BIG))


class P0Instrumentation(unittest.TestCase):
    """D6 P0: log-only fields. They add information to the records and never change a form,
    a size or a decision."""

    def test_chroma_stats(self):
        g = E.chroma_stats(grey_img(40, 30))
        self.assertEqual((g["max"], g["p999"], g["nonzero"], g["grey"]), (0, 0, 0.0, True))
        a = np.zeros((10, 10, 3), np.uint8)
        a[..., 0] = 7                                     # every pixel has spread 7
        c = E.chroma_stats(Image.fromarray(a))
        self.assertEqual((c["max"], c["p999"], c["nonzero"], c["grey"]), (7, 7, 1.0, False))
        a = np.full((100, 100, 3), 90, np.uint8)
        a[0, :5, 0] = 200                                 # 5 of 10 000 pixels (0.05 %): spread 110
        c = E.chroma_stats(Image.fromarray(a))
        self.assertEqual((c["max"], c["p999"], c["nonzero"]), (110, 0, 0.0005))
        a[0, :30, 0] = 200                                # 0.3 %: above the 99.9th percentile
        c = E.chroma_stats(Image.fromarray(a))
        self.assertEqual((c["max"], c["p999"]), (110, 110))
        # the statistics agree with the decision function on every kind of image
        for img in (grey_img(33, 17), photo(64, 48, 3), flat(8, 8)):
            self.assertEqual(E.chroma_stats(img)["grey"], E.achromatic(img))

    def test_estimate(self):
        self.assertEqual(E.est_jpeg_ms(640, 480), {"mmx": 89.0, "scalar": 175.0})
        e = E.est_jpeg_ms(1280, 960)                      # four times the pixels
        self.assertEqual((e["mmx"], e["scalar"]), (356.0, 700.0))

    def test_preference_reason_matches_preferred(self):
        """preference() is the one rule: preferred() is its form, over every combination."""
        lim = E.Limits(10 ** 6, 10 ** 6)
        for s in (4000, 100000):
            for sizes in ({E.RAW: s}, {E.RAW: s, E.DEFLATE: s // 3}, {E.RAW: s, E.JPEG: s // 10},
                          {E.RAW: s, E.DEFLATE: s // 3, E.JPEG: s // 10},
                          {E.RAW: s, E.DEFLATE: s // 3, E.JPEG: s // 2},
                          {E.RAW: s, E.DEFLATE: s * 95 // 100, E.JPEG: s * 96 // 100},
                          {E.RAW: s, E.DEFLATE: s * 2, E.JPEG: s * 2}):
                for k in (2, 4):
                    for kind in ("pixel", "mask"):
                        c = cand(kind, s, sizes, k)
                        form, why = c.preference(lim)
                        self.assertEqual(form, c.preferred(lim))
                        self.assertTrue(why)
        c = cand("pixel", 100000, {E.RAW: 100000, E.DEFLATE: 30000, E.JPEG: 9000}, 4)
        self.assertEqual(c.preference(lim), (E.DEFLATE, "L <= 4 x J"))
        c = cand("pixel", 100000, {E.RAW: 100000, E.DEFLATE: 30000, E.JPEG: 9000}, 2)
        self.assertEqual(c.preference(lim), (E.JPEG, "L > 2 x J"))
        self.assertEqual(c.preference(E.Limits(100, 100))[0], None)

    def test_forms_unchanged_and_record_fields(self):
        """The forms are the ones the encoder functions make by themselves, and the record
        carries the P0 fields."""
        img = photo(96, 64, 4)
        pol = E.Policy(P.RGB555, deflate=True, jpeg=True)
        c = E.pixel_candidate(img, pol)
        self.assertEqual(c.forms[IMG.JPEG], E.encode_jpeg(img, E.quality(c.s), grey=False))
        self.assertEqual(c.forms[IMG.DEFLATE], zlib.compress(E.pack(img, P.RGB555), E.L_LEVEL))
        self.assertEqual(c.chroma, E.chroma_stats(img))
        lim = E.Limits(10 ** 6, 10 ** 6)
        r = E.record(c, lim, IMG.JPEG, "new")
        for k in ("why", "decoded_cost", "px", "k", "eligible", "chroma", "est_j_ms"):
            self.assertIn(k, r)
        self.assertEqual((r["px"], r["decoded_cost"], r["k"]), (96 * 64, 64 + c.s, 2))
        self.assertEqual(r["eligible"], sorted(c.eligible(lim)))
        self.assertEqual(r["est_j_ms"], E.est_jpeg_ms(96, 64))
        self.assertEqual(r["preferred"], c.preferred(lim))
        gc = E.pixel_candidate(grey_img(64, 48), pol)
        self.assertTrue(gc.grey and gc.chroma["grey"])
        m = E.mask_candidate(16, 8, P.MASK1, bytes(E.decoded_size(16, 8, P.MASK1)), pol)
        self.assertIsNone(E.record(m, lim)["est_j_ms"])


if __name__ == "__main__":
    unittest.main()
