"""C2g g2: the image planner (swcore.imgplan): PROTOCOL.md §10.5, IMAGES.md §11.4-§11.5,
D-137 (U1-U5) and the invariants B1-B10 of docs/c2/C2G-SERVER-MIGRATION.md §4.

No Chromium, sockets or hardware. Two kinds of evidence:
- unit cases on candidates of known sizes, checked against values computed in the test;
- a stream oracle: the planner's actions, with real candidates from swcore.imgenc, encoded as a
  protocol 0.4 server stream and checked by the reference decoder (refclient 0.4), which
  evaluates §9.4, §9.4.5, §9.10 and the §10.5 rule U <= A - max(R, D) on its own.

Run from server/: ../.venv/bin/python -m unittest tests.test_imgplan
"""
import os
import random
import sys
import unittest

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

from swcore import imgenc as E  # noqa: E402
from swcore import imgplan as G  # noqa: E402
from swcore.ref04 import P  # noqa: E402

PAL = tuple((r, g, b) for r in (0, 85, 170, 255) for g in (0, 85, 170, 255) for b in (0, 85, 170, 255))


def fake(s, raw=True, l=None, j=None, kind="pixel", k=2):
    """A candidate with forms of given sizes; decoded cost 64 + s."""
    forms = {}
    if raw:
        forms[E.RAW] = bytes(s)
    if l is not None:
        forms[E.DEFLATE] = bytes(l)
    if j is not None:
        forms[E.JPEG] = bytes(j)
    if not forms:
        forms[E.RAW] = bytes(s)
    return E.Candidate(kind, 1, 1, E.RGB555, s, forms, k=k)


def lim(a, r=0, max_images=100, max_encoded=None, max_decoded=None):
    return G.Limits(max_images, a, r, a - r if max_encoded is None else max_encoded,
                    a if max_decoded is None else max_decoded)


def img(key, c, glyph=False):
    return G.ImageIn(key, c, glyph)


def registers(plan):
    return [a for a in plan.actions if a[0] == "register"]


def frees(plan_or_actions):
    acts = plan_or_actions.actions if hasattr(plan_or_actions, "actions") else plan_or_actions
    return [a[1] for a in acts if a[0] == "free"]


class LimitsTest(unittest.TestCase):
    def test_valid_boundaries(self):
        G.Limits(1, 0, 0, 0, 0)                     # zero budget
        G.Limits(1, 1000, 1000, 0, 1000)            # R = A
        G.Limits(1, 1000, 200, 800, 1000)           # max_encoded = A - R, max_decoded = A
        G.Limits(1, G.U32_MAX, 0, G.U32_MAX, G.U32_MAX)

    def test_invalid(self):
        for args in ((0, 1000, 0, 1000, 1000),      # max_images 0
                     (1, 1000, 1001, 0, 1000),      # R > A
                     (1, 1000, 200, 801, 1000),     # max_encoded > A - R
                     (1, 1000, 0, 1000, 1001),      # max_decoded > A
                     (1, -1, 0, 0, 0),
                     (1, G.U32_MAX + 1, 0, 0, 0),
                     (1, 1000, 0, 1000.0, 1000)):
            with self.assertRaises(G.InvalidLimits, msg=args):
                G.Limits(*args)

    def test_capture_needed(self):
        self.assertFalse(G.Limits(1, 0, 0, 0, 0).capture_needed)
        self.assertFalse(G.Limits(1, 1000, 1000, 0, 1000).capture_needed)
        self.assertTrue(G.Limits(1, 1000, 999, 1, 1000).capture_needed)


class Basics(unittest.TestCase):
    def test_zero_budget_and_reserve_only(self):
        for limits in (G.Limits(1, 0, 0, 0, 0), G.Limits(4, 5000, 5000, 0, 5000)):
            pl = G.Planner(limits)
            plan = pl.document(1, [img("a", fake(100, l=20)), img("b", fake(4))])
            self.assertEqual(plan.actions, [])
            self.assertEqual(plan.decisions, {"a": ("placeholder", G.TOO_LARGE),
                                              "b": ("placeholder", G.TOO_LARGE)})
            self.assertEqual(pl.next_id, 1)

    def test_register_in_order_with_monotonic_ids(self):
        pl = G.Planner(lim(100000))
        plan = pl.document(1, [img("a", fake(1000, l=100)), img("b", fake(2000)), img("a", fake(1000, l=100))])
        self.assertEqual([(a[1], a[2].key, a[3]) for a in registers(plan)],
                         [(1, "a", E.DEFLATE), (2, "b", E.RAW)])
        self.assertEqual(plan.decisions, {"a": ("image", 1), "b": ("image", 2)})
        self.assertEqual(pl.used(), 164 + 2064)

    def test_unavailable_and_capture_reasons(self):
        pl = G.Planner(lim(100000))
        plan = pl.document(1, [G.ImageIn("x", None, reason=G.UNAVAILABLE),
                               G.ImageIn("y", None, reason=G.CACHE_FULL)])
        self.assertEqual(plan.decisions, {"x": ("placeholder", G.UNAVAILABLE),
                                          "y": ("placeholder", G.CACHE_FULL)})

    def test_too_large_per_form(self):
        # U2: decoded cost above max_decoded leaves RAW eligible within max_encoded
        pl = G.Planner(lim(10000, max_decoded=1000))
        plan = pl.document(1, [img("a", fake(2000, l=100)), img("b", fake(9937, l=100))])
        self.assertEqual(plan.decisions["a"], ("image", 1))
        self.assertEqual(registers(plan)[0][3], E.RAW)
        # b: L not eligible (decoded cost above max_decoded), RAW eligible (9937 <= max_encoded)
        # but its cost 10001 exceeds A: CACHE_FULL, not TOO_LARGE
        self.assertEqual(plan.decisions["b"], ("placeholder", G.CACHE_FULL))

    def test_too_large_vs_cache_full(self):
        pl = G.Planner(lim(10000, max_encoded=5000, max_decoded=1000))
        plan = pl.document(1, [img("big", fake(5001, l=100)), img("fits", fake(5000))])
        self.assertEqual(plan.decisions["big"], ("placeholder", G.TOO_LARGE))
        self.assertEqual(plan.decisions["fits"], ("image", 1))


class Budget(unittest.TestCase):
    """B1: U <= A - max(R, D), with D over non-RAW images of the paintable documents."""

    def test_reserve_boundary(self):
        # A 10000, R 1000: room 9000 for RAW images
        pl = G.Planner(lim(10000, 1000))
        plan = pl.document(1, [img("a", fake(8936))])            # cost 9000
        self.assertEqual(plan.decisions["a"], ("image", 1))
        pl = G.Planner(lim(10000, 1000))
        plan = pl.document(1, [img("a", fake(8937))])            # cost 9001
        self.assertEqual(plan.decisions["a"], ("placeholder", G.CACHE_FULL))

    def test_d_includes_the_new_image(self):
        # A 10000, R 0; non-RAW, decoded cost 64 + s: needs 64 + e <= 10000 - (64 + s)
        for s, e, ok in ((5000, 4872, True), (5000, 4873, False)):
            pl = G.Planner(lim(10000))
            plan = pl.document(1, [img("a", fake(s, raw=False, l=e))])
            self.assertEqual(plan.decisions["a"][0], "image" if ok else "placeholder", (s, e))

    def test_raw_needs_no_decode_room(self):
        # the same decoded size: RAW fits where the non-RAW form does not
        pl = G.Planner(lim(10000))
        self.assertEqual(pl.document(1, [img("r", fake(6000))]).decisions["r"], ("image", 1))
        pl = G.Planner(lim(10000))
        plan = pl.document(1, [img("l", fake(6000, raw=False, l=4000))])
        self.assertEqual(plan.decisions["l"], ("placeholder", G.CACHE_FULL))
        # a large RAW image registered does not raise D for a later non-RAW image
        pl = G.Planner(lim(20000))
        plan = pl.document(1, [img("r", fake(9000)), img("l", fake(5000, raw=False, l=500))])
        self.assertEqual(plan.decisions["l"], ("image", 2))
        self.assertEqual(pl.d(), 5064)

    def test_max_images(self):
        pl = G.Planner(lim(100000, max_images=2))
        plan = pl.document(1, [img(k, fake(10)) for k in "abc"])
        self.assertEqual([plan.decisions[k][0] for k in "abc"], ["image", "image", "placeholder"])
        self.assertEqual(plan.decisions["c"], ("placeholder", G.CACHE_FULL))
        pl.end_document()
        # next document: images only the previous one uses are freed, LRU then id (U1)
        plan = pl.document(2, [img("d", fake(10)), img("e", fake(10))])
        self.assertEqual(frees(plan), [1, 2])
        self.assertEqual(plan.decisions, {"d": ("image", 3), "e": ("image", 4)})


class Release(unittest.TestCase):
    def test_order_unreferenced_before_previous_only(self):
        pl = G.Planner(lim(100000, max_images=3))
        pl.document(1, [img("k1", fake(10)), img("k2", fake(10))])
        pl.end_document()
        pl.document(2, [img("k3", fake(10))])        # k1, k2 now referenced by no paintable doc
        pl.end_document()
        plan = pl.document(3, [img("k4", fake(10)), img("k5", fake(10))])
        # group a (k1, k2: no paintable document) first, lowest id first; k3 (previous only) kept
        self.assertEqual(frees(plan), [1, 2])
        self.assertIn(3, pl.entries)

    def test_lru_within_group(self):
        pl = G.Planner(lim(100000, max_images=3))
        pl.document(1, [img("a", fake(10)), img("b", fake(10)), img("c", fake(10))])
        pl.end_document()
        pl.document(2, [img("b", fake(10))])                     # b used later than a, c
        pl.end_document()
        plan = pl.document(3, [img("x", fake(10))])
        # group a: a(1) and c(3) last used in document 1, b(2) in document 2: a first (id)
        self.assertEqual(frees(plan), [1])
        pl.end_document()
        plan = pl.document(4, [img("y", fake(10)), img("z", fake(10))])
        # group a: c(3) last used in document 1 before b(2) in document 2, despite its id;
        # x(4) is the previous document's only image and is kept
        self.assertEqual(frees(plan), [3, 2])

    def test_never_frees_what_the_document_refers_to(self):
        pl = G.Planner(lim(100000, max_images=2))
        pl.document(1, [img("a", fake(10)), img("b", fake(10))])
        pl.end_document()
        plan = pl.document(2, [img("a", fake(10)), img("c", fake(10)), img("b", fake(10))])
        # a and b are reused; c cannot be registered without freeing one of them: CACHE_FULL
        self.assertEqual(frees(plan), [])
        self.assertEqual(plan.decisions, {"a": ("image", 1), "c": ("placeholder", G.CACHE_FULL),
                                          "b": ("image", 2)})

    def test_previous_document_retained_outside_documents(self):
        pl = G.Planner(lim(100000))
        pl.document(1, [img("a", fake(10)), img("b", fake(10))])
        self.assertEqual(pl.end_document(), [])
        image, rev, out = pl.out_of_memory(1)
        self.assertTrue(image)
        self.assertEqual(out, [])                     # last document refers to it: kept for now
        plan = pl.document(2, [img("b", fake(10))])
        self.assertEqual(plan.pre_actions, [])        # the last document refers to it
        self.assertEqual(frees(plan), [1])            # freed after BEGIN (transition)

    def test_transition_frees_previous_only_to_lower_d(self):
        # previous document holds a non-RAW image of decoded cost 6064; the new one needs room
        pl = G.Planner(lim(10000))
        pl.document(1, [img("big", fake(6000, raw=False, l=100))])
        pl.end_document()
        self.assertEqual(pl.d(), 6064)
        plan = pl.document(2, [img("n", fake(3000, raw=False, l=4000))])
        # with "big" kept: 164 + 4064 > 10000 - 6064; after freeing it: 4064 <= 10000 - 3064
        self.assertEqual(frees(plan), [1])
        self.assertEqual(plan.decisions["n"], ("image", 2))

    def test_no_needless_frees(self):
        pl = G.Planner(lim(10000))
        pl.document(1, [img("a", fake(100))])
        pl.end_document()
        plan = pl.document(2, [img("huge", fake(20000))])     # TOO_LARGE: nothing freed
        self.assertEqual(frees(plan), [])
        plan2 = G.Planner(lim(10000, max_encoded=10000))
        plan2.document(1, [img("a", fake(100))])
        plan2.end_document()
        p = plan2.document(2, [img("x", fake(9937))])          # cost 10001 > A: never fits
        self.assertEqual(frees(p), [])
        self.assertEqual(p.decisions["x"], ("placeholder", G.CACHE_FULL))

    def test_reuse_raising_d_frees_or_falls_back(self):
        # an image registered earlier, not in the previous document, raises D when reused
        pl = G.Planner(lim(10000))
        pl.document(1, [img("old", fake(5000, raw=False, l=200))])   # U 264, D 5064
        pl.end_document()
        pl.document(2, [img("r", fake(4000))])                       # RAW 4064; U 4328
        pl.end_document()
        # reusing "old" needs U <= 10000 - 5064 = 4936: fits (4328)
        plan = pl.document(3, [img("old", None), img("r", None)])
        self.assertEqual(plan.decisions, {"old": ("image", 1), "r": ("image", 2)})
        pl.end_document()
        # A reused image counts in D from BEGIN_DOCUMENT, so its room must exist then: only images
        # no paintable document needs can be freed for it, before BEGIN_DOCUMENT.
        def setup(big_in_previous):
            pl = G.Planner(lim(10000))
            pl.document(1, [img("old", fake(5000, raw=False, l=200))])   # id 1, U 264, D 5064
            pl.end_document()
            pl.document(2, [img("q", fake(10))])                         # id 2, U 338
            pl.end_document()
            pl.document(3, [img("z", fake(4700))])                       # id 3, U 5102, D 0
            pl.end_document()
            if not big_in_previous:
                pl.document(4, [img("q", None)])                         # z: no paintable doc
                pl.end_document()
            return pl
        # z needed by no paintable document: freed before BEGIN, the reuse fits
        pl = setup(False)
        plan = pl.document(5, [img("old", None)])
        self.assertEqual(frees(plan.pre_actions), [3])
        self.assertEqual(frees(plan), [])
        self.assertEqual(plan.decisions["old"], ("image", 1))
        # z in the previous document: it cannot be freed before BEGIN, and freeing q is not
        # enough: nothing is freed and "old" gets CACHE_FULL
        pl = setup(True)
        plan = pl.document(4, [img("old", None)])
        self.assertEqual(plan.pre_actions, [])
        self.assertEqual(frees(plan), [])
        self.assertEqual(plan.decisions["old"], ("placeholder", G.CACHE_FULL))


class Pressure(unittest.TestCase):
    def test_switch_only_when_the_sum_does_not_fit(self):
        # preferred L (L <= 2J) for both; sum 2 x (64 + 3000) = 6128
        cs = lambda: [img("a", fake(10000, l=3000, j=2000)), img("b", fake(10000, l=3000, j=2000))]  # noqa: E731
        pl = G.Planner(lim(30000, max_decoded=30000))
        plan = pl.document(1, cs())
        self.assertFalse(plan.pressure)
        self.assertEqual([a[3] for a in registers(plan)], [E.DEFLATE, E.DEFLATE])
        # room A - max(R, D') = 16200 - 10064 = 6136... make it smaller than 6128
        pl = G.Planner(lim(16190, max_decoded=16190))
        plan = pl.document(1, cs())
        self.assertTrue(plan.pressure)
        self.assertEqual([a[3] for a in registers(plan)], [E.JPEG, E.JPEG])

    def test_masks_never_switch(self):
        pl = G.Planner(lim(16190, max_decoded=16190))
        plan = pl.document(1, [img("m", fake(10000, l=3000, kind="mask")),
                               img("a", fake(10000, l=3000, j=2000))])
        self.assertTrue(plan.pressure)
        self.assertEqual([a[3] for a in registers(plan)], [E.DEFLATE, E.JPEG])

    def test_room_counts_kept_images(self):
        # the previous document's images reduce the room even though they could be freed
        pl = G.Planner(lim(30000, max_decoded=30000))
        pl.document(1, [img("k", fake(8000))])                  # RAW, 8064
        pl.end_document()
        plan = pl.document(2, [img("a", fake(10000, l=3000, j=2000)),
                               img("b", fake(10000, l=3000, j=2000))])
        # room 30000 - 10064 - 8064 = 11872 >= 6128: no pressure
        self.assertFalse(plan.pressure)
        pl = G.Planner(lim(24000, max_decoded=24000))
        pl.document(1, [img("k", fake(8000))])
        pl.end_document()
        plan = pl.document(2, [img("a", fake(10000, l=3000, j=2000)),
                               img("b", fake(10000, l=3000, j=2000))])
        # room 24000 - 10064 - 8064 = 5872 < 6128: pressure
        self.assertTrue(plan.pressure)


class Glyphs(unittest.TestCase):
    def test_share(self):
        # A 8000, R 0, RAW glyphs (D 0): share 1000 of encoded cost
        pl = G.Planner(lim(8000))
        plan = pl.document(1, [img("g1", fake(936), glyph=True), img("g2", fake(1), glyph=True),
                               img("p", fake(1000))])
        self.assertEqual(plan.decisions["g1"], ("image", 1))          # 1000 <= 1000
        self.assertEqual(plan.decisions["g2"], ("placeholder", G.CACHE_FULL))
        self.assertEqual(plan.decisions["p"], ("image", 2))

    def test_share_uses_d(self):
        # a non-RAW glyph of decoded cost 4064: room 8000 - 4064 = 3936, share 492
        pl = G.Planner(lim(8000))
        plan = pl.document(1, [img("g", fake(4000, raw=False, l=429), glyph=True)])   # cost 493
        self.assertEqual(plan.decisions["g"], ("placeholder", G.CACHE_FULL))
        pl = G.Planner(lim(8000))
        plan = pl.document(1, [img("g", fake(4000, raw=False, l=428), glyph=True)])   # cost 492
        self.assertEqual(plan.decisions["g"], ("image", 1))


class Reports(unittest.TestCase):
    def test_cache_overflow(self):
        pl = G.Planner(lim(100000))
        pl.document(1, [img("a", fake(100)), img("b", fake(100))])
        pl.end_document()
        u = pl.used()
        self.assertTrue(pl.cache_overflow(1))
        self.assertEqual(pl.used(), u - 164)
        self.assertFalse(pl.cache_overflow(1))          # once
        self.assertFalse(pl.cache_overflow(99))
        plan = pl.document(2, [img("a", fake(100)), img("b", fake(100))])
        self.assertEqual(plan.decisions, {"a": ("image", 3), "b": ("image", 2)})
        self.assertNotIn(1, frees(plan))                # B5: never a message for a refused id

    def test_out_of_memory_never_lowers_u(self):
        pl = G.Planner(lim(100000))
        pl.document(1, [img("a", fake(100)), img("b", fake(100))])
        pl.end_document()
        u = pl.used()
        image, rev, out = pl.out_of_memory(1)           # id 1 and revision 1: both
        self.assertEqual((image, rev, out), (True, True, []))
        self.assertEqual(pl.used(), u)
        plan = pl.document(2, [img("a", fake(100))])
        # never referred to again: freed after BEGIN, the content registered under a new id
        self.assertEqual(frees(plan), [1])
        self.assertEqual(plan.decisions["a"], ("image", 3))
        self.assertEqual(pl.out_of_memory(2), (True, True, []))    # b: previous only -> pending
        pl.end_document()

    def test_out_of_memory_revision_only_and_unknown(self):
        pl = G.Planner(lim(100000))
        pl.document(7, [img("a", fake(100))])
        pl.end_document()
        self.assertEqual(pl.out_of_memory(7), (False, True, []))
        self.assertEqual(pl.out_of_memory(8), (False, False, []))
        self.assertEqual(pl.used(), 164)

    def test_out_of_memory_unreferenced_image_freed_at_once(self):
        pl = G.Planner(lim(100000))
        pl.document(1, [img("a", fake(100))])
        pl.end_document()
        pl.document(2, [img("b", fake(100))])
        pl.end_document()
        image, rev, out = pl.out_of_memory(1)
        self.assertEqual(out, [("free", 1)])

    def test_report_during_document_waits(self):
        pl = G.Planner(lim(100000))
        pl.document(1, [img("a", fake(100))])
        self.assertEqual(pl.decode_failed(1), [])       # the document being sent refers to it
        self.assertEqual(pl.end_document(), [])         # now the last document refers to it
        plan = pl.document(2, [img("a", fake(100))])
        self.assertEqual(frees(plan), [1])
        self.assertEqual(plan.decisions["a"], ("placeholder", G.DECODING_FAILED))
        self.assertEqual(plan.actions, [("free", 1)])
        pl.end_document()
        plan = pl.document(3, [img("a", fake(100))])
        self.assertEqual(plan.decisions["a"], ("placeholder", G.DECODING_FAILED))

    def test_decode_no_memory(self):
        pl = G.Planner(lim(100000))
        pl.document(1, [img("a", fake(100))])
        pl.end_document()
        pl.decode_no_memory(1)
        pl.decode_no_memory(5)
        self.assertEqual(pl.stats["decode_no_memory"], 1)
        self.assertEqual(pl.used(), 164)
        self.assertEqual(pl.document(2, [img("a", None)]).decisions["a"], ("image", 1))


class Ids(unittest.TestCase):
    def test_exhaustion(self):
        pl = G.Planner(lim(100000), start_id=G.ID_MAX - 1)
        plan = pl.document(1, [img("a", fake(10)), img("b", fake(10))])
        self.assertEqual(plan.decisions, {"a": ("image", G.ID_MAX - 1), "b": ("image", G.ID_MAX)})
        pl.end_document()
        # D-137 U14: UNAVAILABLE for every new image; reuse still works; nothing wraps
        plan = pl.document(2, [img("c", fake(10)), img("a", fake(10)), img("d", fake(10))])
        self.assertEqual(plan.decisions, {"c": ("placeholder", G.UNAVAILABLE),
                                          "a": ("image", G.ID_MAX - 1),
                                          "d": ("placeholder", G.UNAVAILABLE)})
        self.assertFalse([a for a in plan.actions if a[0] == "register"])
        self.assertEqual(pl.next_id, G.ID_MAX + 1)
        self.assertEqual(pl.stats["ids_exhausted"], 2)

    def test_never_reused(self):
        pl = G.Planner(lim(1000, max_images=1))
        ids = []
        for n in range(6):
            plan = pl.document(n + 1, [img(f"k{n}", fake(10))])
            ids.append(plan.decisions[f"k{n}"][1])
            pl.end_document()
            if n % 2:
                pl.cache_overflow(ids[-1])
        self.assertEqual(ids, sorted(set(ids)))


class Substitute(unittest.TestCase):
    def test_placeholder_geometry_and_masks(self):
        recs = [
            {"op": P.RECT, "object_id": 1, "parent_id": 0, "paint_order": 0, "header_flags": 0,
             "clip": None, "bounds": (0, 0, 64, 64), "flags": 0, "fill": (0, 0, 0),
             "borders": [(0, 0, (0, 0, 0))] * 4},
            {"op": P.DRAW_IMAGE, "object_id": 2, "parent_id": 1, "paint_order": 1,
             "header_flags": 1, "clip": (64, 64, 640, 640), "image_id": "a",
             "dest": (128, 192, 640, 320)},
            {"op": P.DRAW_IMAGE, "object_id": 3, "parent_id": 0, "paint_order": 2,
             "header_flags": 0, "clip": None, "image_id": "b", "dest": (0, 0, 64, 64)},
            {"op": P.DRAW_MASK, "object_id": 4, "parent_id": 0, "paint_order": 3,
             "header_flags": 0, "clip": None, "image_id": "m", "color": (1, 2, 3),
             "dest": (0, 0, 64, 64)},
            {"op": P.DRAW_MASK, "object_id": 5, "parent_id": 0, "paint_order": 4,
             "header_flags": 0, "clip": None, "image_id": "n", "color": (1, 2, 3),
             "dest": (0, 0, 64, 64)},
        ]
        dec = {"a": ("placeholder", G.CACHE_FULL), "b": ("image", 9), "m": ("image", 10),
               "n": ("placeholder", G.CACHE_FULL)}
        out = G.substitute(recs, dec, P.DRAW_IMAGE, P.DRAW_MASK, P.IMAGE_PLACEHOLDER)
        self.assertEqual([r["object_id"] for r in out], [1, 2, 3, 4])
        ph = out[1]
        self.assertEqual(ph, {"op": P.IMAGE_PLACEHOLDER, "object_id": 2, "parent_id": 1,
                              "paint_order": 1, "header_flags": 1, "clip": (64, 64, 640, 640),
                              "dest": (128, 192, 640, 320), "reason": G.CACHE_FULL})
        self.assertEqual(P.document_cost(ph), P.document_cost(recs[1]))
        self.assertEqual(out[2]["image_id"], 9)
        self.assertEqual(out[3]["image_id"], 10)
        P.encode_frame(ph)                              # encodable as a 0.4 frame


# ------------------------------------------------------------------ independent model
class Model:
    """U, D and the release rules recomputed from the planner's actions and decisions only."""

    def __init__(self, limits):
        self.lim = limits
        self.reg = {}               # id -> (encoded cost, decoded cost if non-RAW else 0)
        self.prev = set()
        self.highest = 0

    def check(self, refs):
        u = sum(c for c, _ in self.reg.values())
        d = max((self.reg[i][1] for i in refs if i in self.reg), default=0)
        assert u <= self.lim.image_budget - max(self.lim.decode_reserve, d), (u, d)
        assert len(self.reg) <= self.lim.max_images

    def document(self, plan):
        cur = {v[1] for v in plan.decisions.values() if v[0] == "image"}
        self.outside(plan.pre_actions)                  # before BEGIN_DOCUMENT
        reused = {i for i in cur if i in self.reg}
        self.check(self.prev | reused)                  # at BEGIN: every reuse counts in D
        for a in plan.actions:
            if a[0] == "free":
                assert a[1] in self.reg, "free of a gone id"          # B5
                assert a[1] not in cur, "free of an image the document refers to"
                del self.reg[a[1]]
            else:
                _, iid, im, codec = a
                assert iid > self.highest                            # B10
                self.highest = iid
                c = im.candidate
                n = c.size(codec)
                assert n <= self.lim.max_encoded                      # B3
                if codec != E.RAW:
                    assert c.decoded_cost <= self.lim.max_decoded
                self.reg[iid] = (64 + n, c.decoded_cost if codec != E.RAW else 0)
            self.check(self.prev | cur)
        return cur

    def outside(self, actions):
        for a in actions:
            assert a[0] == "free" and a[1] in self.reg and a[1] not in self.prev
            del self.reg[a[1]]
        self.check(self.prev)


class Randomized(unittest.TestCase):
    def test_invariants_with_reports(self):
        rnd = random.Random(20261210)
        for trial in range(300):
            a = rnd.choice((0, 500, 4000, 20000, 100000))
            r = rnd.randint(0, a)
            limits = G.Limits(rnd.choice((1, 2, 3, 8, 50)), a, r, rnd.randint(0, a - r),
                              rnd.randint(0, a))
            pl, m = G.Planner(limits), Model(limits)
            keys = [f"k{i}" for i in range(12)]
            sizes = {k: rnd.choice((4, 50, 300, 2000, 9000)) for k in keys}
            for rev in range(1, 9):
                ims = []
                for k in rnd.sample(keys, rnd.randint(0, 8)):
                    s = sizes[k]
                    c = fake(s, l=max(7, s * rnd.randint(1, 12) // 10),
                             j=rnd.choice((None, max(136, s // rnd.randint(2, 9)))),
                             kind=rnd.choice(("pixel", "pixel", "mask")))
                    if c.kind == "mask":
                        c.forms.pop(E.JPEG, None)
                        c.sizes.pop(E.JPEG, None)
                    ims.append(G.ImageIn(k, c, glyph=rnd.random() < 0.2))
                plan = pl.document(rev, ims)
                m.prev = m.document(plan)
                for _ in range(rnd.randint(0, 2)):
                    ids = sorted(m.reg) or [1]
                    subj = rnd.choice(ids + [rev, 999999])
                    kind = rnd.randrange(4)
                    if kind == 0 and pl.cache_overflow(subj):
                        del m.reg[subj]
                    elif kind == 1:
                        m.outside(pl.out_of_memory(subj)[2])
                    elif kind == 2:
                        m.outside(pl.decode_failed(subj))
                    else:
                        pl.decode_no_memory(subj)
                m.outside(pl.end_document())
            self.assertEqual(set(m.reg), set(pl.entries), trial)


# ------------------------------------------------------------------ stream oracle
def photo(w, h, seed):
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:h, 0:w].astype(np.float64)
    a = np.stack([128 + 100 * np.sin(x / 7.0 + seed), 128 + 90 * np.cos(y / 5.0),
                  128 + 60 * np.sin((x + y) / 9.0)], axis=-1) + rng.normal(0, 8, (h, w, 3))
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGB")


def flat_img(w, h, seed):
    return Image.new("RGB", (w, h), ((seed * 53) % 256, (seed * 97) % 256, (seed * 31) % 256))


class StreamBuilder:
    def __init__(self, fmt, features):
        self.out = bytearray(P.server_preamble())
        tl = [P.encode_tlv(P.T_FEATURES, {"features": sorted(features)})]
        self.frame({"op": P.HELLO_ACK, "session_id": 1, "max_message": 65536, "ping_interval": 30,
                    "charset": 1, "pixel_format": fmt, "tlvs": tl})

    def frame(self, m):
        self.out += P.encode_frame(m)

    def actions(self, actions):
        for a in actions:
            if a[0] == "free":
                self.frame({"op": P.FREE_IMAGE, "image_id": a[1]})
                continue
            _, iid, im, codec = a
            c = im.candidate
            data = c.data(codec)
            self.frame({"op": P.REGISTER_IMAGE, "image_id": iid, "width": c.width,
                        "height": c.height, "format": c.fmt, "codec": codec,
                        "decoded_size": c.s, "encoded_size": len(data)})
            for off in range(0, len(data), 32768):
                self.frame({"op": P.IMAGE_DATA, "image_id": iid, "offset": off,
                            "data": data[off:off + 32768]})


class StreamOracle(unittest.TestCase):
    def run_session(self, fmt, features, limits, seed, docs=10):
        rnd = random.Random(seed)
        pol = E.Policy(fmt, PAL, deflate=11 in features, jpeg=12 in features)
        pool = []
        for i in range(14):
            w, h = rnd.choice(((8, 8), (24, 16), (40, 30), (64, 48), (96, 20)))
            src = photo(w, h, i) if i % 3 else flat_img(w, h, i)
            pool.append((f"p{i}", E.pixel_candidate(src, pol)))
        if 9 in features:
            for i in range(4):
                mf = E.MASK2 if 10 in features and i % 2 else E.MASK1
                w, h = 16 + 8 * i, 12
                n = E.decoded_size(w, h, mf)
                data = bytes((x * 37 + i) & 0xFF if x % 5 else 0 for x in range(n))
                pool.append((f"m{i}", E.mask_candidate(w, h, mf, data, pol)))
        sb = StreamBuilder(fmt, features)
        pl = G.Planner(limits)
        stats = {"image": 0, "placeholder": 0}
        for rev in range(1, docs + 1):
            chosen = rnd.sample(pool, rnd.randint(1, 8))
            recs = []
            for n, (key, c) in enumerate(chosen):
                hdr = {"object_id": n + 1, "parent_id": 0, "paint_order": n, "header_flags": 0,
                       "clip": None, "image_id": key, "dest": (0, n * 64 * 50, c.width * 64, c.height * 64)}
                if c.kind == "mask":
                    recs.append(dict(hdr, op=P.DRAW_MASK, color=(10, 20, 30)))
                else:
                    recs.append(dict(hdr, op=P.DRAW_IMAGE))
            plan = pl.document(rev, [G.ImageIn(k, c, glyph=rnd.random() < 0.15) for k, c in chosen])
            out = G.substitute(recs, plan.decisions, P.DRAW_IMAGE, P.DRAW_MASK, P.IMAGE_PLACEHOLDER)
            for v in plan.decisions.values():
                stats[v[0]] += 1
            sb.actions(plan.pre_actions)
            sb.frame({"op": P.BEGIN_DOCUMENT, "revision": rev, "width": 640 * 64, "height": 400 * 64 * 50,
                      "background": (255, 255, 255), "flags": 0,
                      "cost": sum(P.document_cost(o) for o in out), "url": b"http://test.invalid/",
                      "title": b"t"})
            sb.actions(plan.actions)
            for o in out:
                sb.frame(o)
            sb.frame({"op": P.END_DOCUMENT, "revision": rev, "object_count": len(out), "build_ms": 0})
            sb.actions(pl.end_document())
        session = P.Session("s2c", True, 65536, 1, fmt, len(PAL), features,
                            image_budget=limits.image_budget, decode_reserve=limits.decode_reserve,
                            max_encoded=limits.max_encoded, max_decoded=limits.max_decoded,
                            max_images=limits.max_images)
        _, frames, problems = P.decode_stream(bytes(sb.out), session)
        # stream-level problems, and every frame's own (the §10.5 check is on END_DOCUMENT)
        problems = problems + [f"frame {n}: {q}" for n, fr in enumerate(frames) for q in fr.problems]
        self.assertEqual(problems, [], (fmt, features, limits))
        self.assertTrue(any(fr.op == P.END_DOCUMENT for fr in frames))
        return stats

    def test_profiles(self):
        total = {"image": 0, "placeholder": 0}
        cases = [
            (E.RGB555, {9, 10, 11, 12}, G.Limits(64, 200000, 30000, 170000, 200000)),
            (E.RGB555, {9, 10, 11, 12}, G.Limits(4, 20000, 4000, 16000, 20000)),     # tight
            (E.PAL8, {11, 12}, G.Limits(8, 30000, 6000, 24000, 30000)),
            (E.RGB565, {11}, G.Limits(16, 40000, 5000, 35000, 40000)),               # DEFLATE only
            (E.RGB888, {12}, G.Limits(16, 60000, 10000, 50000, 60000)),              # JPEG only
            (E.RGB555, set(), G.Limits(16, 40000, 0, 40000, 40000)),                 # RAW only
            (E.RGB555, {9, 11, 12}, G.Limits(2, 9000, 3000, 6000, 3000)),            # small max_decoded
            (E.RGB888, {11, 12}, G.Limits(16, 12000, 500, 11500, 12000)),            # D binds
            (E.RGB555, {9, 11, 12}, G.Limits(32, 9000, 200, 8800, 9000)),            # D binds
            (E.RGB555, {11, 12}, G.Limits(1, 0, 0, 0, 0)),                           # zero budget
            (E.RGB555, {11, 12}, G.Limits(5, 8000, 8000, 0, 8000)),                  # R = A
        ]
        for i, (fmt, feats, limits) in enumerate(cases):
            for seed in range(3):
                st = self.run_session(fmt, feats, limits, 100 * i + seed)
                for k in total:
                    total[k] += st[k]
        # both outcomes are exercised
        self.assertGreater(total["image"], 50)
        self.assertGreater(total["placeholder"], 20)


if __name__ == "__main__":
    unittest.main()
