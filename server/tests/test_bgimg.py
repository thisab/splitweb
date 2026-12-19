"""Diagnostics D1-D3 (D-221): the background-image layer classifier and the log notes.
Browser tests over tests/pages/bgimg.html follow with the fixtures.

Run from server/: ../.venv/bin/python -m unittest tests.test_bgimg
"""
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)


class Classifier(unittest.TestCase):
    def test_layers(self):
        from browsing.convert import bg_layers
        cases = {
            "none": (),
            "": (),
            'url("a.png")': ("url",),
            'url("data:image/svg+xml,<svg a=\'(1,2)\'>"), linear-gradient(red, blue)': ("url", "gradient"),
            'image-set(url("a") 1x, url("b") 2x)': ("image-set",),
            '-webkit-image-set(url("x") 1x)': ("image-set",),
            "repeating-radial-gradient(circle, rgb(1, 2, 3) 0px, red 10px), conic-gradient(red, blue)":
                ("gradient", "gradient"),
            "-webkit-linear-gradient(top, red, blue)": ("gradient",),
            'cross-fade(url("a"), url("b"), 50%)': ("other",),
            'url("a\\"b,c(")': ("url",),
            "paint(foo)": ("other",),
            'url("unterminated': ("url",),
        }
        for v, want in cases.items():
            self.assertEqual(bg_layers(v), want, v)

    def test_long_value(self):
        """A data: URL of a megabyte costs one find per quoted string, not a scan per character."""
        import time
        from browsing.convert import bg_layers
        v = 'url("data:image/png;base64,' + "A" * (1 << 20) + '"), linear-gradient(red, blue)'
        t0 = time.perf_counter()
        self.assertEqual(bg_layers(v), ("url", "gradient"))
        self.assertLess(time.perf_counter() - t0, 0.05)


class Notes(unittest.TestCase):
    def test_paint_note(self):
        """D1: the lines of captures other than a load carry the bitmaps by kind and the boxes clipped out."""
        from browsing.worker import paint_note
        st = {"bitmaps": 3, "bitmap_kinds": {"img": 2, "svg": 1}, "bitmap_reused": 1,
              "not_captured": {"UNAVAILABLE": 1}, "clipped_out": 4}
        self.assertEqual(paint_note(st), "; 3 bitmaps {'img': 2, 'svg': 1} (1 reused, not captured "
                                         "{'UNAVAILABLE': 1}), 4 clipped out")
        self.assertEqual(paint_note({}), "; 0 bitmaps {} (0 reused, not captured 0), 0 clipped out")

    def test_bg_and_flat_notes(self):
        from browsing.worker import bg_note, flat_note
        self.assertEqual(bg_note({}), "")
        self.assertEqual(bg_note({"bg_images": {"boxes": 0}}), "")
        self.assertEqual(flat_note({"flat_bitmaps": {"checked": 0}}), "")
        b = {"boxes": 2, "in_view": 1, "pseudo": 1, "layers": {"url": 1, "gradient": 1}, "in_bitmap": 0,
             "text_clip": 0, "not_drawn": 2, "bare": 1, "with_content": 1, "by_element": {"DIV": 1, "::before": 1},
             "area": 100, "ms": 0.1}
        self.assertIn("2 not drawn (1 bare, 1 with content over them)", bg_note({"bg_images": b}))
        f = {"count": 1, "checked": 4, "kinds": {"img": 1}, "translucent": 1, "transitions": 1, "animated": 0, "ms": 0.2}
        self.assertEqual(flat_note({"flat_bitmaps": f}), "; 1 flat bitmaps of 4 checked {'img': 1} (1 translucent, "
                                                         "1 with transitions, 0 animated), 0.2 ms")


if __name__ == "__main__":
    unittest.main()
