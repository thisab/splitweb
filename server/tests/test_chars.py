"""Character classification of checkpoint 3.3 (D-098): substitutions keep meaning, and
what has no windows-1252 form stays Chromium's glyph. Run from server/."""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from browsing.chars import classify, glyph_spans  # noqa: E402


def kinds(text, **kw):
    return [(c, how, data, v) for c, how, data, v in classify(text, **kw)]


class CharsTest(unittest.TestCase):
    def test_native_and_compatible(self):
        out = kinds("é−‑′⋅ ")
        self.assertEqual([d for _, _, d, _ in out], [b"\xe9", b"-", b"-", b"'", b"\xb7", b" "])
        self.assertTrue(all(h == "text" for _, h, _, _ in out))

    def test_meaning_is_not_changed(self):
        # relations, arrows, Greek, superscript n, script and double-struck letters
        for ch in "≤≠→αⁿ\U0001d4afℝ∖":
            self.assertEqual(kinds(ch)[0][1], "glyph", ch)

    def test_invisible_characters(self):
        out = kinds("a​b⁠c﻿d⁢e‍f")
        self.assertEqual(b"".join(d for _, _, d, _ in out), b"abcdef")
        self.assertEqual(sum(1 for _, h, _, _ in out if h == "drop"), 5)

    def test_soft_hyphen(self):
        self.assertEqual(kinds("hy­phen")[2][1], "drop")
        self.assertEqual(kinds("hy­", at_end=True)[-1][2], b"-")

    def test_marks(self):
        # composed by NFC into windows-1252; no precomposed form: one glyph cluster
        self.assertEqual(kinds("é")[0][2], b"\xe9")
        self.assertEqual(kinds("x̂"), [("x̂", "glyph", b"", None)])
        self.assertEqual(kinds("©︎")[0][2], b"\xa9")       # text presentation
        self.assertEqual(kinds("©️")[0][1], "glyph")       # emoji presentation

    def test_emoji_sequences_are_one_cluster(self):
        self.assertEqual(len(kinds("\U0001f44d\U0001f3fd")), 1)
        self.assertEqual(len(kinds("\U0001f468‍\U0001f469")), 1)

    def test_mathematical_letters(self):
        out = kinds("\U0001d447\U0001d41a\U0001d5ba\U0001d68aℎ")
        self.assertEqual([(d, v) for _, _, d, v in out], [
            (b"T", ("Serif", False, True)), (b"a", ("Serif", True, False)),
            (b"a", ("Sans", False, False)), (b"a", ("Mono", False, False)),
            (b"h", ("Serif", False, True))])

    def test_glyph_runs_keep_joiners(self):
        # ZWNJ inside an Arabic word stays in the run's text (it changes the shaping);
        # a space ends the run
        items = classify("\u0645\u064a\u200c\u062e a \u03b1\u03b2")
        spans = glyph_spans(items)
        self.assertEqual(spans[0], ("\u0645\u064a\u200c\u062e", 3, 0))
        self.assertEqual(spans[3], spans[0])
        self.assertEqual(spans[7], ("\u03b1\u03b2", 2, 7))


if __name__ == "__main__":
    unittest.main()
