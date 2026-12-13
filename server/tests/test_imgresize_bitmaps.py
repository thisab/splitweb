"""D6.2: the adaptive resolution inside the capture pipeline (browsing/bitmaps.py with a fake page
source), the conditional admission of imgsrc.CaptureLimits and the cause of a planner refusal.
No Chromium, no sockets. Run from server/."""
import os
import sys
import unittest
from unittest import mock

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

from browsing.bitmaps import Bitmaps  # noqa: E402
from swcore import imgenc as E  # noqa: E402
from swcore import imgplan as G  # noqa: E402
from swcore import imgresize as R  # noqa: E402
from swcore import imgsrc as S  # noqa: E402
from test_imgplan import fake, img, lim  # noqa: E402
from test_imgresize import fake_fidelity, noisy_photo, photo, text_image  # noqa: E402
from test_imgsrc import FakeSource  # noqa: E402

FMT = E.RGB555
POLICY = E.Policy(FMT, deflate=True, jpeg=True)


def page_of(*items):
    """A page image with each (x, y, Image) pasted; returns (page, [box of each])."""
    w = max(x + i.width for x, y, i in items) + 10
    h = max(y + i.height for x, y, i in items) + 10
    page = Image.new("RGB", (w, h), (255, 255, 255))
    boxes = []
    for x, y, i in items:
        page.paste(i, (x, y))
        boxes.append((x, y, x + i.width, y + i.height))
    return page, boxes


def run(items, limits, mode="availability", stretch=True, kinds=None, viewport=None):
    page, boxes = page_of(*items)
    store = S.CandidateStore(POLICY, limits)
    strat = R.Strategy(R.Config(R.resolve_mode(mode, FMT) if mode == "auto" else mode), FMT, stretch)
    bm = Bitmaps(FakeSource(page), POLICY, limits, store, page_area=10 ** 9, viewport=viewport, strategy=strat)
    objs = []
    for n, b in enumerate(boxes):
        bm.request((kinds or {}).get(n, "img"), b[0], b[1], b[2] - b[0], b[3] - b[1], None, objs.append)
    images = bm.resolve()
    return bm, images, objs, boxes, strat


def roomy(**kw):
    a = dict(max_images=100, image_budget=8_000_000, decode_reserve=1_000_000, max_encoded=2_000_000,
             max_decoded=4_000_000)
    a.update(kw)
    room = a["image_budget"] - a["decode_reserve"]
    a["max_encoded"] = min(a["max_encoded"], room)
    a["max_decoded"] = min(a["max_decoded"], a["image_budget"])
    return G.Limits(**a)


# an image 600 x 400 is 480 kB decoded at 16 bpp: over max_encoded and over max_decoded below
TIGHT = dict(max_encoded=150_000, max_decoded=300_000, image_budget=600_000, decode_reserve=300_000)


class Availability(unittest.TestCase):
    def test_too_large_photograph_is_reduced_and_drawn_into_its_box(self):
        bm, images, objs, boxes, strat = run([(10, 10, photo(600, 400))], roomy(**TIGHT))
        (key, im), = images.items()
        self.assertIsNotNone(im.candidate)
        self.assertIsNotNone(im.candidate.preferred(roomy(**TIGHT).per_image))
        self.assertGreater(im.candidate.resized["factor"], 1.0)
        self.assertEqual(im.candidate.resized["orig"], [600, 400])
        x0, y0, x1, y1 = boxes[0]
        self.assertEqual(objs[0]["dest"], (x0 * 64, y0 * 64, (x1 - x0) * 64, (y1 - y0) * 64))   # geometry kept
        self.assertEqual(objs[0]["image_id"], key)
        self.assertLess(im.candidate.width * im.candidate.height, 600 * 400)
        self.assertEqual(bm.stats["resize"]["admission"], 1)
        self.assertEqual(bm.stats["resize"]["images"], 1)

    def test_without_stretch_or_off_it_stays_a_placeholder(self):
        for kw in ({"stretch": False}, {"mode": "off"}):
            bm, images, objs, _, _ = run([(10, 10, photo(600, 400))], roomy(**TIGHT), **kw)
            (im,) = images.values()
            self.assertEqual(im.reason, G.TOO_LARGE, kw)
            self.assertIsNone(im.candidate)
            self.assertNotIn("resize", bm.stats)

    def test_protected_content_keeps_its_placeholder_and_is_never_encoded(self):
        for crop in (text_image(600, 400), noisy_photo(600, 400)):
            bm, images, _, _, strat = run([(10, 10, crop)], roomy(**TIGHT))
            (im,) = images.values()
            self.assertEqual(im.reason, G.TOO_LARGE)
            self.assertIsNone(im.candidate)
            self.assertEqual(len(bm.store.entries) if hasattr(bm.store, "entries") else 0, 0)

    def test_kinds_that_may_not_be_reduced(self):
        for kind in ("svg", "mask", "glyph", "effect"):
            _, images, _, _, _ = run([(10, 10, photo(600, 400))], roomy(**TIGHT), kinds={0: kind})
            self.assertTrue(all(im.reason == G.TOO_LARGE or im.candidate is None for im in images.values()), kind)
        _, images, _, _, _ = run([(10, 10, photo(600, 400))], roomy(**TIGHT), kinds={0: "canvas"})
        self.assertIsNotNone(next(iter(images.values())).candidate)

    def test_a_fitting_image_is_untouched(self):
        im0 = photo(300, 200)
        bm, images, _, _, _ = run([(10, 10, im0)], roomy())
        (key, im), = images.items()
        self.assertIsNone(im.candidate.resized)
        self.assertEqual(im.candidate.width, 300)
        self.assertEqual(bm.stats.get("resize", {}).get("images", 0), 0)

    def test_document_demand_is_fitted_with_the_smallest_reductions(self):
        items = [(10, 10 + 230 * n, photo(300, 200, seed=n + 3)) for n in range(4)]
        free = roomy()
        _, base, _, _, _ = run(items, free)
        demand, _, _ = R.doc_demand([i.candidate for i in base.values()], free)
        # the decoded cost of the largest image takes most of the room: the room left (A - D)
        # holds 80% of the encoded demand, and only smaller images lower D
        d0 = max(i.candidate.decoded_cost for i in base.values())
        tight = roomy(image_budget=d0 + int(demand * 0.8), decode_reserve=0)
        self.assertGreater(demand, R.doc_demand([i.candidate for i in base.values()], tight)[1])
        bm, images, _, _, strat = run(items, tight)
        d2, room2, _ = R.doc_demand([i.candidate for i in images.values()], tight)
        self.assertLessEqual(d2, room2)
        self.assertTrue(all(im.candidate is not None for im in images.values()))
        self.assertGreater(bm.stats["resize"]["availability"], 0)
        self.assertLessEqual(max(im.candidate.resized["factor"] for im in images.values() if im.candidate.resized), 2.0)

    def test_an_image_that_cannot_be_reduced_does_not_stop_the_fit(self):
        """A protected crop with no eligible form (it will be TOO_LARGE at send time) and
        photographs over the room: the photographs are still reduced until the demand fits."""
        cands = {}

        class Fake:
            def __init__(self, kind_ok, size):
                self.size_ = size
                self.decoded_cost = 64 + size
                self.ok = kind_ok

            def preferred(self, per):
                return E.DEFLATE if self.ok else None

            def size(self, form):
                return self.size_

            def pressure_form(self, per):
                return E.DEFLATE

        strat = R.Strategy(R.Config("availability"), FMT, True)
        big = photo(300, 200, seed=4)
        slots = {"text": {"img": None, "orig": None, "f": 1.0, "key": "text", "cand": Fake(False, 10), "resizable": False},
                 "p": {"img": big, "orig": big, "f": 1.0, "key": "p", "cand": Fake(True, 90_000), "resizable": True}}

        def encode(red):
            return ("r", red.size), Fake(True, red.width * red.height // 2)
        lim = roomy(image_budget=150_000, decode_reserve=0)     # room 150 000 - D: the photograph does not fit
        n = strat.fit(slots, lim, FMT, encode)
        self.assertGreater(n, 0)
        self.assertGreater(slots["p"]["f"], 1.0)
        self.assertEqual(slots["text"]["f"], 1.0)
        d, room, _ = R.doc_demand([s["cand"] for s in slots.values()], lim)
        self.assertLessEqual(d, room)

    def test_replaced_candidates_are_not_pinned_with_the_page(self):
        """The fit encodes the original and possibly intermediate reductions; only what the page
        sends stays pinned in the candidate store, the rest is ordinary LRU."""
        items = [(10, 10 + 230 * n, photo(300, 200, seed=n + 3)) for n in range(4)]
        _, base, _, _, _ = run(items, roomy())
        demand, _, _ = R.doc_demand([i.candidate for i in base.values()], roomy())
        d0 = max(i.candidate.decoded_cost for i in base.values())
        bm, images, _, _, _ = run(items, roomy(image_budget=d0 + int(demand * 0.8), decode_reserve=0))
        self.assertGreater(bm.stats["resize"]["fit_steps"], 0)
        self.assertEqual(bm.store.current, {bm.store.full_key(k) for k in images})
        self.assertGreater(len(bm.store.entries), len(images))       # the replaced ones still exist, unpinned

    def test_limit_not_helped_by_reduction_is_not_reduced(self):
        items = [(10, 10 + 230 * n, photo(300, 200, seed=n + 3)) for n in range(3)]
        bm, images, _, _, _ = run(items, roomy(max_images=2))
        self.assertEqual(sum(1 for im in images.values() if im.candidate.resized), 0)

    def test_c2_failure_is_conditional_on_a_reduction(self):
        # C2: the crops' decoded sizes may not exceed 16 x room. A huge photograph would fail it.
        limits = roomy(image_budget=4_000_000, decode_reserve=3_900_000, max_encoded=2_000_000, max_decoded=4_000_000)
        cap = S.CaptureLimits(limits, FMT)
        self.assertEqual(cap.admit((0, 0, 1200, 1200), 1200, 1200), G.CACHE_FULL)
        cap = S.CaptureLimits(limits, FMT)
        self.assertIsNone(cap.admit((0, 0, 1200, 1200), 1200, 1200, shrink=True))
        why, f = cap.conditional[(0, 0, 1200, 1200)]
        self.assertEqual(why, G.CACHE_FULL)
        # S is counted at the smallest factor that fits C2, and nothing smaller is ever sent
        rw, rh = R.reduced_size(1200, 1200, f)
        self.assertEqual(cap.s_total, E.decoded_size(rw, rh, FMT))
        self.assertLessEqual(cap.s_total, S.C2_FACTOR * cap.room)
        smaller = [g for g, _ in R.ladder_for(1200, 1200) if g < f]
        for g in smaller:
            self.assertGreater(E.decoded_size(*R.reduced_size(1200, 1200, g), FMT), S.C2_FACTOR * cap.room)

    def test_reserved_c2_size_holds_with_non_monotone_fidelity(self):
        """A crop admitted under C2 at x2 whose fidelity fails at 2 but passes at 1.5 and 3 is sent
        at 3: never at 1.5 (over the size reserved at capture), never a placeholder; in `balanced`
        too, whose performance plan starts from that factor."""
        table = {1.5: 0.95, 2.0: 0.70, 3.0: 0.90, 4.0: 0.90}
        limits = roomy(image_budget=4_000_000, decode_reserve=3_950_000, max_encoded=2_000_000, max_decoded=4_000_000)
        cap = S.CaptureLimits(limits, FMT)
        self.assertIsNone(cap.admit((0, 0, 1200, 1200), 1200, 1200, shrink=True))
        self.assertEqual(cap.conditional[(0, 0, 1200, 1200)][1], 2.0)
        for mode in ("availability", "balanced"):
            with mock.patch.object(R, "ssim_y", fake_fidelity(table)):
                _, images, _, _, _ = run([(0, 0, photo(1200, 1200, seed=6))], limits, mode=mode)
            sent = [im.candidate for im in images.values()]
            self.assertEqual(len(sent), 1, mode)
            self.assertIsNotNone(sent[0], f"{mode}: left as a placeholder")
            self.assertEqual(sent[0].resized["factor"], 3.0, mode)
            rw, rh = R.reduced_size(1200, 1200, 3.0)
            self.assertLessEqual(E.decoded_size(rw, rh, FMT), cap.s_total)

    def test_fit_measures_past_a_non_monotone_failure(self):
        """An image with no eligible form whose fidelity fails at 1.5 and 2 but passes at 3 is
        reduced to 3 instead of being left to a placeholder."""
        class Fake:
            def __init__(self, ok, size):
                self.ok, self.size_, self.decoded_cost = ok, size, size

            def preferred(self, per):
                return E.DEFLATE if self.ok else None

            def size(self, form):
                return self.size_

            def pressure_form(self, per):
                return E.DEFLATE
        strat = R.Strategy(R.Config("availability"), FMT, True)
        big = photo(300, 300, seed=5)
        strat.classes["p"] = R.Class(True, "photograph")
        slots = {"p": {"img": big, "orig": big, "f": 1.0, "key": "p", "cand": Fake(False, 1), "resizable": True}}

        def encode(red):                                   # eligible from x3 (100 x 100) down
            return ("r", red.size), Fake(red.width <= 100, red.width * red.height)
        table = {1.5: 0.70, 2.0: 0.75, 3.0: 0.85, 4.0: 0.90}
        with mock.patch.object(R, "ssim_y", fake_fidelity(table)):
            strat.fit(slots, roomy(), FMT, encode)
        self.assertEqual(slots["p"]["f"], 3.0)
        self.assertIsNotNone(slots["p"]["cand"].preferred(None))

    def test_c1_and_c3_are_never_conditional(self):
        cap = S.CaptureLimits(roomy(image_budget=100_000, decode_reserve=100_000), FMT)
        self.assertEqual(cap.admit((0, 0, 10, 10), 10, 10, shrink=True), G.TOO_LARGE)
        cap = S.CaptureLimits(roomy(), FMT)
        cap.px_total = S.C3_PIXELS
        self.assertEqual(cap.admit((0, 0, 100, 100), 100, 100, shrink=True), G.UNAVAILABLE)


class Performance(unittest.TestCase):
    def test_balanced_reduces_before_encoding_and_keeps_the_box(self):
        bm, images, objs, boxes, _ = run([(0, 0, photo(800, 600))], roomy(), mode="balanced")
        (key, im), = images.items()
        self.assertEqual(im.candidate.resized["why"], "performance")
        self.assertLessEqual(im.candidate.width * im.candidate.height, 250_000)
        self.assertNotEqual(key, S.pixel_key(photo(800, 600)))                # the original was not the image
        self.assertEqual(objs[0]["dest"], (0, 0, 800 * 64, 600 * 64))
        self.assertEqual(bm.stats["resize"]["performance"], 1)
        self.assertEqual(len(bm.store.entries), 1)                            # only the reduced image was encoded

    def test_availability_never_reduces_for_speed(self):
        _, images, _, _, _ = run([(0, 0, photo(800, 600))], roomy(), mode="availability")
        self.assertIsNone(next(iter(images.values())).candidate.resized)

    def test_aggregate_viewport_budget(self):
        items = [(0, 200 * n, photo(450, 190, seed=n + 1)) for n in range(5)]    # 85.5 kpx each, 427 kpx in view
        bm, images, _, _, _ = run(items, roomy(), mode="speed", viewport={"width": 800, "height": 600})
        sent = sum(im.candidate.width * im.candidate.height for im in images.values())
        self.assertLessEqual(sent, 500_000)
        _, base, _, _, _ = run(items, roomy(), mode="balanced", viewport={"width": 800, "height": 600})
        self.assertTrue(all(im.candidate.resized is None for im in base.values()))

    def test_stable_across_documents(self):
        items = [(0, 0, photo(800, 600))]
        _, a, _, _, _ = run(items, roomy(), mode="balanced")
        _, b, _, _, _ = run(items, roomy(), mode="balanced")
        self.assertEqual(list(a), list(b))

    def test_protected_images_are_left_at_full_size_in_balanced_mode(self):
        bm, images, _, _, _ = run([(0, 0, text_image(800, 600))], roomy(), mode="balanced")
        self.assertIsNone(next(iter(images.values())).candidate.resized)

    def test_codec_after_reduction_is_chosen_on_the_reduced_image(self):
        _, images, _, _, _ = run([(0, 0, photo(800, 600))], roomy(), mode="balanced")
        c = next(iter(images.values())).candidate
        self.assertEqual(c.kind, "pixel")
        self.assertTrue(set(c.forms) & {E.DEFLATE, E.JPEG, E.RAW})
        self.assertIsNotNone(c.preferred(roomy().per_image))


class Causes(unittest.TestCase):
    def test_count_exhaustion_is_named(self):
        pl = G.Planner(lim(100000, max_images=2))
        plan = pl.document(1, [img(k, fake(10)) for k in "abc"])
        self.assertEqual(plan.decisions["c"], ("placeholder", G.CACHE_FULL))
        self.assertEqual(pl.stats.get("no_room_count"), 1)

    def test_bytes_exhaustion_is_named(self):
        pl = G.Planner(lim(100000))
        plan = pl.document(1, [img("a", fake(60000)), img("b", fake(60000))])
        self.assertEqual(plan.decisions["b"], ("placeholder", G.CACHE_FULL))
        self.assertEqual(pl.stats.get("no_room_bytes"), 1)


class Option(unittest.TestCase):
    def parse(self, *argv):
        import argparse
        from swcore import session as SS
        ap = argparse.ArgumentParser()
        SS.add_common_args(ap)
        return ap.parse_args(list(argv))

    def test_default_is_auto_and_values_are_checked(self):
        self.assertEqual(self.parse().image_resize, "auto")
        for v in R.SETTINGS:
            self.assertEqual(self.parse("--image-resize", v).image_resize, v)
        with self.assertRaises(SystemExit):
            self.parse("--image-resize", "aggressive")

    def test_session_defaults_by_negotiated_format(self):
        """auto: only a verified native 5-6-5 session (RGB565) is performance-oriented; PAL8 (an 8 bpp
        display or the 2 MiB profile on a high-colour one), RGB555 and RGB888 stay availability-oriented."""
        got = {name: R.resolve_mode("auto", f) for name, f in (("pal8", E.PAL8), ("rgb555", E.RGB555),
                                                                ("rgb565", E.RGB565), ("rgb888", E.RGB888))}
        self.assertEqual(got, {"pal8": "availability", "rgb555": "availability", "rgb565": "balanced",
                               "rgb888": "availability"})

    def test_the_five_settings_are_distinct(self):
        """One photograph, roomy limits and then tight ones: what each setting does."""
        def out(mode, limits):
            _, images, _, _, _ = run([(0, 0, photo(800, 600))], limits, mode=mode)
            (im,) = images.values()
            return None if im.candidate is None else im.candidate.width * im.candidate.height
        roomy_px = {m: out(m, roomy()) for m in ("off", "availability", "balanced", "speed")}
        self.assertEqual(roomy_px["off"], 480_000)
        self.assertEqual(roomy_px["availability"], 480_000)          # nothing needs reducing
        self.assertLessEqual(roomy_px["balanced"], 250_000)
        self.assertLessEqual(roomy_px["speed"], 100_000)
        self.assertGreater(roomy_px["balanced"], roomy_px["speed"])
        tight = {m: out(m, roomy(**TIGHT)) for m in ("off", "availability", "balanced", "speed")}
        self.assertIsNone(tight["off"])                              # TOO_LARGE
        for m in ("availability", "balanced", "speed"):
            self.assertIsNotNone(tight[m], m)
        self.assertLess(tight["availability"], 480_000)
        # auto is the mode its format resolves to
        for fmt, mode in ((E.RGB565, "balanced"), (E.PAL8, "availability"), (E.RGB555, "availability")):
            self.assertEqual(R.resolve_mode("auto", fmt), mode)


if __name__ == "__main__":
    unittest.main()
