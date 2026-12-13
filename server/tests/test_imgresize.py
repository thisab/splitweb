"""D6.2: classification, reduction, fidelity and the performance plan of swcore/imgresize.py
(pure functions and the per-session caches; no Chromium, no sockets). Run from server/."""
import os
import sys
import unittest
from unittest import mock

import numpy as np
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

from swcore import imgenc as E  # noqa: E402
from swcore import imgresize as R  # noqa: E402


def photo(w, h, seed=1, noise=4):
    """A synthetic photograph: smooth structure with fine-grain noise. It is a photograph for the
    classifier (zlib/JPEG ratio well above 4, hundreds of thousands of colours) and survives a
    reduction by 2 above the fidelity floor."""
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:h, 0:w].astype(np.float64)
    a = np.stack([128 + 70 * np.sin(x / (23 + k) + y / (31 + k)) + 30 * np.sin(x / (7 + k) * 0.3 + y / (9 + k) * 0.2)
                  for k in range(3)], -1)
    a = a + rng.normal(0, noise, (h, w, 3))
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGB")


def noisy_photo(w, h, seed=1):
    """A photograph whose fine detail does not survive a reduction (SSIM 0.74 at 2)."""
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:h, 0:w].astype(np.float64)
    a = np.stack([128 + 90 * np.sin(x / (9 + k) + y / (13 + k)) for k in range(3)], -1) + rng.normal(0, 12, (h, w, 3))
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGB")


def text_image(w=320, h=160):
    im = Image.new("RGB", (w, h), (255, 255, 255))
    d = ImageDraw.Draw(im)
    for k in range(h // 14):
        d.text((4, 2 + 14 * k), "Legacy browser text 1234567890 line %d" % k, fill=(10, 10, 10))
    return im


def sprite_sheet(w=320, h=160):
    im = Image.new("RGB", (w, h), (255, 255, 255))
    d = ImageDraw.Draw(im)
    for r in range(4):
        for c in range(8):
            d.ellipse((6 + c * 38, 6 + r * 38, 30 + c * 38, 30 + r * 38), fill=(40 + c * 20, 60 + r * 40, 200 - c * 15))
    return im


def gradient(w=320, h=160):
    a = np.zeros((h, w, 3), np.uint8)
    x = np.linspace(0, 255, w)
    a[..., 0] = x[None, :]
    a[..., 2] = (255 - x)[None, :]
    a[..., 1] = 120
    return Image.fromarray(a, "RGB")


def ssim_reference(x, y):
    """Whole-image SSIM, float64, as the D6 study."""
    def luma(a):
        a = a.astype(np.float64)
        return 0.299 * a[..., 0] + 0.587 * a[..., 1] + 0.114 * a[..., 2]
    g = np.exp(-(np.arange(11) - 5.0) ** 2 / (2 * 1.5 ** 2))
    g /= g.sum()

    def filt(a):
        h, w = a.shape
        t = sum(g[k] * a[:, k:w - 10 + k] for k in range(11))
        return sum(g[k] * t[k:h - 10 + k, :] for k in range(11))
    x, y = luma(x), luma(y)
    c1, c2 = (0.01 * 255) ** 2, (0.03 * 255) ** 2
    mx, my = filt(x), filt(y)
    sxx, syy, sxy = filt(x * x) - mx * mx, filt(y * y) - my * my, filt(x * y) - mx * my
    return float((((2 * mx * my + c1) * (2 * sxy + c2)) / ((mx * mx + my * my + c1) * (sxx + syy + c2))).mean())


def fake_fidelity(table):
    """A deterministic stand-in for imgresize.ssim_y: the score of each ladder factor from `table`
    (factor -> SSIM_y), so that non-monotone results can be tested; caching and the measurement
    count stay the real ones."""
    def f(orig, red, max_px=None, band=48):
        g = orig.shape[1] / red.shape[1]
        return table[min(R.LADDER, key=lambda x: abs(x - g))]
    return f


def stretched(a, red):
    h, w = a.shape[:2]
    r = np.asarray(red)
    return r[(np.arange(h) * r.shape[0]) // h][:, (np.arange(w) * r.shape[1]) // w]


class ModesTest(unittest.TestCase):
    def test_auto_uses_only_the_negotiated_format(self):
        self.assertEqual(R.resolve_mode("auto", E.RGB565), "balanced")
        self.assertEqual(R.resolve_mode("auto", E.RGB565), "balanced")
        for fmt in (E.PAL8, E.RGB555, E.RGB888):
            self.assertEqual(R.resolve_mode("auto", fmt), "availability")

    def test_explicit_modes_apply_to_every_format(self):
        for mode in R.MODES:
            for fmt in E.PIXEL_FORMATS:
                self.assertEqual(R.resolve_mode(mode, fmt), mode)

    def test_unknown_setting_rejected(self):
        with self.assertRaises(ValueError):
            R.resolve_mode("fast", E.PAL8)
        with self.assertRaises(ValueError):
            R.Config(mode="fast")

    def test_budgets_belong_to_the_performance_modes_only(self):
        self.assertEqual((R.Config("balanced").image_px, R.Config("balanced").view_px), (250_000, 500_000))
        self.assertEqual((R.Config("speed").image_px, R.Config("speed").view_px), (100_000, 250_000))
        for m in ("off", "availability"):
            self.assertIsNone(R.Config(m).image_px)
            self.assertFalse(R.Config(m).performance)
        self.assertFalse(R.Config("off").enabled)


class GeometryTest(unittest.TestCase):
    def test_ladder_sizes(self):
        self.assertEqual(R.ladder_for(960, 640), [(1.5, (640, 427)), (2.0, (480, 320)),
                                                  (3.0, (320, 213)), (4.0, (240, 160))])

    def test_ladder_never_repeats_a_size_or_goes_to_zero(self):
        for w, h in ((64, 64), (65, 64), (5, 3), (1, 1)):
            sizes = [s for _, s in R.ladder_for(w, h)]
            self.assertEqual(len(sizes), len(set(sizes)))
            self.assertTrue(all(a >= 1 and b >= 1 for a, b in sizes))

    def test_reduce_image_size_and_mode(self):
        im = photo(300, 200)
        red = R.reduce_image(im, 2.0)
        self.assertEqual(red.size, (150, 100))
        self.assertEqual(red.mode, "RGB")

    def test_exact_grey_stays_exact_grey_when_reduced(self):
        g = np.asarray(photo(200, 120).convert("L"))
        im = Image.fromarray(np.stack([g, g, g], -1), "RGB")
        self.assertTrue(E.achromatic(im))
        for f in R.LADDER:
            self.assertTrue(E.achromatic(R.reduce_image(im, f)), f)


class ClassifyTest(unittest.TestCase):
    cfg = R.Config("balanced")

    def test_photograph(self):
        c = R.classify(photo(320, 240), self.cfg)
        self.assertTrue(c.photo, c)

    def test_protected_content(self):
        for name, im in (("text", text_image()), ("sprites", sprite_sheet()), ("gradient", gradient())):
            c = R.classify(im, self.cfg)
            self.assertFalse(c.photo, (name, c))

    def test_small_images_are_never_photographs(self):
        c = R.classify(photo(63, 200), self.cfg)
        self.assertFalse(c.photo)
        self.assertIn("side", c.why)

    def test_flat_colour_guard(self):
        a = np.asarray(photo(320, 240)).copy()
        a[:, :200] = (250, 250, 250)               # more than 40 % of the pixels in one colour
        c = R.classify(Image.fromarray(a, "RGB"), R.Config("balanced", ratio_min=0.0))
        self.assertFalse(c.photo)
        self.assertIn("flat", c.why)

    def test_sampled_analysis_agrees_with_the_whole_image(self):
        big = photo(1200, 800, seed=4)                   # above analysis_px: strips
        self.assertLess(R.analysis_array(np.asarray(big), self.cfg.analysis_px).shape[0], 800)
        whole = R.classify(big, R.Config("balanced", analysis_px=10 ** 9))
        part = R.classify(big, self.cfg)
        self.assertEqual(whole.photo, part.photo)
        self.assertLess(abs(whole.ratio - part.ratio), 1.0)
        for im in (text_image(1200, 800), sprite_sheet(1200, 800), gradient(1200, 800)):
            self.assertFalse(R.classify(im, self.cfg).photo)

    def test_exact_grey_photograph_counts_grey_levels(self):
        """A grey crop has at most 256 values, so the 256-colour gate excluded every grey photograph
        that does not use all of them. For exactly grey crops the gate counts grey levels (at least
        128); the ratio and flat-colour tests are unchanged and still protect grey text, UI and line art."""
        g = np.asarray(photo(320, 240).convert("L"))
        im = Image.fromarray(np.stack([g, g, g], -1), "RGB")
        self.assertTrue(E.achromatic(im))                         # exact-grey detection is unchanged
        self.assertFalse(E.achromatic(photo(320, 240)))
        self.assertLess(len(np.unique(g)), 256)
        self.assertTrue(R.classify(im, self.cfg).photo)
        # few levels: posterized grey stays protected by the level gate
        post = Image.fromarray(np.stack([(g // 32) * 32] * 3, -1), "RGB")
        c = R.classify(post, self.cfg)
        self.assertFalse(c.photo)
        # a colour image with the same number of colours is still judged by the 256-colour gate
        near = np.stack([g, g, g], -1).copy()
        near[0, 0, 0] ^= 1                                        # one pixel off grey: not exactly grey
        self.assertFalse(R.classify(Image.fromarray(near, "RGB"), self.cfg).photo)

    def test_grey_protected_content_stays_protected(self):
        def grey(im):
            a = np.asarray(im.convert("L"))
            return Image.fromarray(np.stack([a, a, a], -1), "RGB")
        for im in (text_image(600, 400), sprite_sheet(), gradient(600, 400)):
            self.assertFalse(R.classify(grey(im), self.cfg).photo)
        rng = np.random.default_rng(1)
        dither = (rng.random((400, 600)) > 0.5).astype(np.uint8) * 255
        self.assertFalse(R.classify(Image.fromarray(np.stack([dither] * 3, -1), "RGB"), self.cfg).photo)


class SsimTest(unittest.TestCase):
    def test_identical_is_one(self):
        a = np.asarray(photo(120, 90))
        self.assertAlmostEqual(R.ssim_y(a, a), 1.0, places=6)

    def test_bands_equal_the_whole_image_measure(self):
        im = photo(300, 210, seed=2)
        a = np.asarray(im)
        for f in (1.5, 2.0, 4.0):
            red = np.asarray(R.reduce_image(im, f))
            self.assertAlmostEqual(R.ssim_y(a, red), ssim_reference(a, stretched(a, red)), places=4)

    def test_bands_equal_the_reference_across_sizes_and_band_boundaries(self):
        """Heights around the band (48 rows + 10 overlap) and window edges, narrow and wide
        images, odd sizes, every ladder factor and several band heights: the banded value is the
        float64 whole-image value to 1e-4 (float32 rounding: 3e-5 at worst, on 11-column images
        with a x4 reduction), and the banding itself changes nothing (equal to the unbanded float32
        value to 1e-6)."""
        worst = split = 0.0
        for h in (11, 12, 21, 47, 48, 49, 57, 58, 59, 96, 97, 106, 107, 144, 145, 200):
            for w in (11, 12, 31, 64, 129):
                im = photo(w, h, seed=h + w)
                a = np.asarray(im)
                for f in R.LADDER:
                    red = R.reduce_image(im, f)
                    ref = ssim_reference(a, stretched(a, red))
                    for band in (48, 17):
                        v = R.ssim_y(a, np.asarray(red), band=band)
                        worst = max(worst, abs(v - ref))
                        split = max(split, abs(v - R.ssim_y(a, np.asarray(red), band=10 ** 6)))
        self.assertLess(worst, 1e-4)
        self.assertLess(split, 1e-6)

    def test_bands_edge_cases(self):
        im = photo(64, 64)
        a = np.asarray(im)
        flat = np.full((60, 60, 3), 90, np.uint8)
        self.assertAlmostEqual(R.ssim_y(flat, flat), 1.0, places=6)           # no variance
        self.assertAlmostEqual(R.ssim_y(a[:10], a[:10]), 1.0)                 # smaller than the window: identical
        self.assertEqual(R.ssim_y(a[:10], np.zeros((10, 64, 3), np.uint8)), 0.0)
        black, white = np.zeros((40, 40, 3), np.uint8), np.full((40, 40, 3), 255, np.uint8)
        self.assertLess(R.ssim_y(black, white), 0.01)
        one = np.asarray(R.reduce_image(im, 4.0))
        self.assertTrue(0.0 <= R.ssim_y(a, one) <= 1.0)

    def test_sampling_applies_only_above_the_cap(self):
        im = photo(200, 150, seed=9)
        a = np.asarray(im)
        red = np.asarray(R.reduce_image(im, 2.0))
        self.assertEqual(R.ssim_y(a, red, max_px=10 ** 9), R.ssim_y(a, red, max_px=a.shape[0] * a.shape[1]))

    def test_fidelity_falls_with_the_reduction(self):
        im = photo(300, 210)
        a = np.asarray(im)
        v = [R.ssim_y(a, np.asarray(R.reduce_image(im, f))) for f in R.LADDER]
        self.assertEqual(v, sorted(v, reverse=True))

    def test_sampled_bands_stay_near_the_whole_value(self):
        im = photo(600, 500, seed=3)
        a = np.asarray(im)
        red = np.asarray(R.reduce_image(im, 2.0))
        whole = R.ssim_y(a, red, max_px=10 ** 9)
        part = R.ssim_y(a, red, max_px=100_000)
        self.assertLess(abs(whole - part), 0.03)

    def test_text_is_damaged_by_reduction(self):
        im = text_image()
        v = R.ssim_y(np.asarray(im), np.asarray(R.reduce_image(im, 2.0)))
        self.assertLess(v, 0.8)


class StrategyTest(unittest.TestCase):
    def make(self, mode="balanced", stretch=True):
        return R.Strategy(R.Config(mode), E.RGB565, stretch)

    def test_inactive_without_stretch_or_when_off(self):
        self.assertFalse(self.make(stretch=False).active)
        self.assertFalse(self.make("off").active)
        self.assertTrue(self.make().active)

    def test_passes_only_for_photographs_within_the_floor(self):
        s = self.make()
        self.assertTrue(s.passes("t", text_image(), 1.0))              # no reduction is always allowed
        self.assertFalse(s.passes("t", text_image(), 2.0))
        self.assertTrue(s.passes("p", photo(320, 240), 2.0))
        self.assertFalse(s.passes("n", noisy_photo(320, 240), 2.0))   # a photograph, but the detail goes
        self.assertTrue(s.classify("n", noisy_photo(320, 240)).photo)
        self.assertEqual(s.largest_ok("n", noisy_photo(320, 240), 4.0), 1.0 if not s.passes("n", noisy_photo(320, 240), 1.5) else 1.5)

    def test_each_factor_is_measured_once(self):
        s = self.make()
        im = photo(320, 240)
        s.passes("p", im, 2.0)
        s.passes("p", im, 2.0)
        self.assertEqual(s.stats["ssim_runs"], 1)
        s.passes("p", im, 1.5)
        self.assertEqual(s.stats["ssim_runs"], 2)

    def test_no_inference_across_factors(self):
        """SSIM is not monotone in f (x1.5 often scores below x2): a pass at 2 must not imply a
        pass at 1.5, and a failure at 1.5 must not hide a pass at 2."""
        s = self.make()
        s.classes["k"] = R.Class(True, "photograph")
        s.fid["k"] = {1.5: 0.79, 2.0: 0.81}
        im = photo(320, 240)
        self.assertFalse(s.passes("k", im, 1.5))
        self.assertTrue(s.passes("k", im, 2.0))
        self.assertEqual(s.first_passing("k", im, [1.5, 2.0, 3.0]), 2.0)
        self.assertEqual(s.admit_factor("k", im, E.RGB555, None), 2.0)
        self.assertEqual(s.stats["ssim_runs"], 0)
        # a pass at 2 says nothing about 1.5 either way: 1.5 is measured
        s.fid["k"] = {2.0: 0.95}
        s.passes("k", im, 1.5)
        self.assertEqual(s.stats["ssim_runs"], 1)

    NONMONO = {1.5: 0.70, 2.0: 0.75, 3.0: 0.85, 4.0: 0.90}    # fails at 1.5 and 2, passes at 3 and 4

    def test_availability_measures_past_a_non_monotone_failure(self):
        """Availability: the alternative is a placeholder, so a failure at 2 does not skip 3."""
        s = self.make("availability")
        im = photo(320, 240)
        s.classes["k"] = R.Class(True, "photograph")
        with mock.patch.object(R, "ssim_y", fake_fidelity(self.NONMONO)):
            self.assertEqual(s.admit_factor("k", im, E.RGB555, None), 3.0)
            self.assertEqual(s.stats["ssim_runs"], 3)              # 1.5, 2 and 3 measured; 4 not needed
            self.assertEqual(s.admit_factor("k", im, E.RGB555, None, f_min=2.0), 3.0)
            self.assertEqual(s.stats["ssim_runs"], 3)              # cached
            self.assertIsNone(s.admit_factor("k", im, E.RGB555, None, f_min=5.0))

    def test_performance_stops_at_the_first_failure_from_two(self):
        """Performance: conservative early termination, documented: 3 would pass but is not
        measured once 2 failed; the fallback is the full-size image, never a lower fidelity."""
        s = self.make("balanced")
        im = photo(320, 240)
        s.classes["k"] = R.Class(True, "photograph")
        with mock.patch.object(R, "ssim_y", fake_fidelity(self.NONMONO)):
            self.assertEqual(s.largest_ok("k", im, 4.0), 1.0)
            self.assertEqual(sorted(s.fid["k"]), [1.5, 2.0])       # 3 and 4 never measured
            self.assertIsNone(s.first_passing("k", im, [3.0, 4.0]))
            self.assertEqual(s.first_passing("k", im, [3.0, 4.0], skip=False), 3.0)

    def test_conservative_inference_from_two_upwards(self):
        """A failure at 2 or more is a failure above it (no measurement); never a pass inferred."""
        s = self.make()
        s.classes["k"] = R.Class(True, "photograph")
        s.fid["k"] = {2.0: 0.70}
        im = photo(320, 240)
        self.assertFalse(s.passes("k", im, 3.0))
        self.assertFalse(s.passes("k", im, 4.0))
        self.assertEqual(s.stats["ssim_runs"], 0)
        s.fid["k"] = {1.5: 0.70}                                  # a failure at 1.5 implies nothing
        s.passes("k", im, 2.0)
        self.assertEqual(s.stats["ssim_runs"], 1)

    def test_a_failing_photograph_costs_two_measurements(self):
        s = self.make()
        im = noisy_photo(640, 480)
        self.assertEqual(s.largest_ok("n", im, 4.0), 1.0 if not s.passes("n", im, 1.5) else 1.5)
        self.assertLessEqual(s.stats["ssim_runs"], 2)

    def test_caches_are_bounded(self):
        s = self.make()
        s.cfg  # noqa: B018
        for i in range(R.CACHE_ENTRIES + 50):
            s._put(s.classes, i, R.Class(False, "x"))
            s._put(s.fid, i, {})
        self.assertEqual(len(s.classes), R.CACHE_ENTRIES)
        self.assertEqual(len(s.fid), R.CACHE_ENTRIES)
        self.assertNotIn(0, s.classes)

    def test_cached_results_are_used_not_recomputed(self):
        s = self.make()
        im = photo(320, 240)
        s.classify("p", im)
        s.classify("p", im)
        self.assertEqual((s.stats["classified"], s.stats["class_hits"]), (1, 1))


def entry(im, rects, resizable=True):
    return {"img": im, "rects": rects, "resizable": resizable}


class PerformancePlanTest(unittest.TestCase):
    def test_nothing_without_a_performance_mode(self):
        big = photo(800, 600)
        for mode in ("off", "availability"):
            s = R.Strategy(R.Config(mode), E.RGB565, True)
            self.assertEqual(s.plan_performance({"a": entry(big, [(0, 0, 800, 600)])}, 480), {})
        s = R.Strategy(R.Config("balanced"), E.RGB565, False)
        self.assertEqual(s.plan_performance({"a": entry(big, [(0, 0, 800, 600)])}, 480), {})

    def test_image_budget_balanced_and_speed(self):
        big = photo(800, 600, seed=5)                              # 480 000 px
        for mode, limit in (("balanced", 250_000), ("speed", 100_000)):
            s = R.Strategy(R.Config(mode), E.RGB565, True)
            f = s.plan_performance({"a": entry(big, [(0, 0, 800, 600)])}, 4000)
            self.assertIn("a", f, mode)
            rw, rh = R.reduced_size(800, 600, f["a"])
            self.assertLessEqual(rw * rh, limit, mode)
            # the smallest sufficient step: the previous one would not fit
            prev = [g for g in R.LADDER if g < f["a"]]
            if prev:
                pw, ph = R.reduced_size(800, 600, prev[-1])
                self.assertGreater(pw * ph, limit)

    def test_fidelity_floor_limits_the_reduction(self):
        # a photograph whose detail does not survive: speed mode would want 3, the floor allows less
        noisy = noisy_photo(800, 600, seed=7)
        s = R.Strategy(R.Config("speed"), E.RGB565, True)
        out = s.plan_performance({"n": entry(noisy, [(0, 0, 800, 600)])}, 4000)
        self.assertLessEqual(out.get("n", 1.0), 1.5)
        self.assertTrue(all(s.passes("n", noisy, f) for f in [out["n"]]) if "n" in out else True)

    def test_a_window_that_cannot_meet_its_budget_is_not_partly_reduced(self):
        # a screen dominated by content that cannot be reduced: reducing the small photograph would
        # lose quality without bringing the window under budget
        s = R.Strategy(R.Config("speed"), E.RGB565, True)
        out = s.plan_performance({"small": entry(photo(200, 200), [(0, 0, 200, 200)]),
                                  "text": entry(text_image(900, 500), [(0, 300, 900, 800)])}, 4000)
        self.assertEqual(out, {})
        self.assertGreaterEqual(s.stats["unmet_view"], 1)

    def test_small_images_and_protected_images_are_left_alone(self):
        s = R.Strategy(R.Config("balanced"), E.RGB565, True)
        out = s.plan_performance({"small": entry(photo(200, 200), [(0, 0, 200, 200)]),
                                  "text": entry(text_image(900, 500), [(0, 300, 900, 800)]),
                                  "icon": entry(photo(900, 500), [(0, 900, 900, 1400)], resizable=False)}, 4000)
        self.assertEqual(out, {})

    def test_aggregate_viewport_budget(self):
        # five 400 x 300 photographs (120 000 px each, under the image budget) stacked: a window of
        # the whole stack holds 600 000 sent px against 500 000 allowed in balanced mode
        imgs = {k: entry(photo(400, 300, seed=10 + k), [(0, 300 * k, 400, 300 * (k + 1))]) for k in range(5)}
        s = R.Strategy(R.Config("balanced"), E.RGB565, True)
        out = s.plan_performance(imgs, 1500)
        sent = sum(np.prod(R.reduced_size(400, 300, out.get(k, 1.0))) for k in imgs)
        self.assertLessEqual(sent, 500_000)
        self.assertTrue(out)
        # a window of two images (240 000 px) never exceeds the budget: nothing changes
        self.assertEqual(R.Strategy(R.Config("balanced"), E.RGB565, True).plan_performance(imgs, 600), {})

    def test_speed_budget_applies_to_each_image_too(self):
        imgs = {k: entry(photo(400, 300, seed=10 + k), [(0, 300 * k, 400, 300 * (k + 1))]) for k in range(2)}
        out = R.Strategy(R.Config("speed"), E.RGB565, True).plan_performance(imgs, 300)
        self.assertEqual(set(out), {0, 1})                       # 120 000 px each above 100 000
        for f in out.values():
            self.assertLessEqual(np.prod(R.reduced_size(400, 300, f)), 100_000)

    def test_unmet_budget_is_recorded_and_protected_images_stay(self):
        imgs = {"t": entry(text_image(900, 500), [(0, 0, 900, 500)]),
                "u": entry(text_image(900, 500) , [(0, 500, 900, 1000)])}
        imgs["u"]["img"] = imgs["u"]["img"].copy()
        s = R.Strategy(R.Config("speed"), E.RGB565, True)
        self.assertEqual(s.plan_performance(imgs, 2000), {})
        self.assertGreaterEqual(s.stats["unmet_view"], 1)

    def test_the_plan_does_not_depend_on_the_order_of_the_images(self):
        a = {k: entry(photo(500, 400, seed=20 + k), [(0, 400 * k, 500, 400 * (k + 1))]) for k in range(3)}
        b = dict(reversed(list(a.items())))
        pa = R.Strategy(R.Config("speed"), E.RGB565, True).plan_performance(a, 900)
        pb = R.Strategy(R.Config("speed"), E.RGB565, True).plan_performance(b, 900)
        self.assertEqual(pa, pb)

    def test_stable_across_calls(self):
        a = {k: entry(photo(500, 400, seed=30 + k), [(0, 400 * k, 500, 400 * (k + 1))]) for k in range(3)}
        s = R.Strategy(R.Config("balanced"), E.RGB565, True)
        first = s.plan_performance(a, 900)
        runs = s.stats["ssim_runs"]
        self.assertEqual(s.plan_performance(a, 900), first)
        self.assertEqual(s.stats["ssim_runs"], runs)               # served from the caches


if __name__ == "__main__":
    unittest.main()
