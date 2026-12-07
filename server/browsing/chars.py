"""Characters of a text run and the protocol's windows-1252 text (checkpoint 3.3, D-098).

A run's text is split into clusters: a base character and the characters that
render with it (combining marks, variation selectors, emoji modifiers, a zero-width
joiner and the character it joins). Each cluster is one of:

- "text": drawn natively; its windows-1252 byte(s) are in `data`. This includes
  characters that are not in windows-1252 but have an equivalent there that looks the
  same and means the same (COMPAT), and the plain letters and digits of the
  Mathematical Alphanumeric Symbols block, drawn in the face their name gives
  (`variant`);
- "drop": draws nothing and takes no room (format characters: zero-width spaces and
  joiners, bidi controls, invisible math operators, a soft hyphen inside a line);
- "glyph": no native equivalent: the converter shows Chromium's pixels for it, or "?"
  if it cannot.

Substitutions never change meaning: a character is replaced only by one that a reader
takes for the same symbol (a minus sign by a hyphen-minus, a prime by an apostrophe, a
mathematical italic x by an italic x). Relations, arrows, Greek letters, script,
fraktur and double-struck letters, superscripts beyond the three in windows-1252, and
any character whose look matters keep Chromium's glyph.

The converter takes each cluster's advance from the character Chromium drew, never
from the replacement, so the layout does not move.
"""
import unicodedata

# Not in windows-1252, same symbol in windows-1252. Each entry was chosen by hand.
COMPAT = {
    "‐": "-",      # HYPHEN
    "‑": "-",      # NON-BREAKING HYPHEN
    "‒": "–",  # FIGURE DASH -> en dash
    "―": "—",  # HORIZONTAL BAR -> em dash
    "−": "-",      # MINUS SIGN -> hyphen-minus (ASCII's minus)
    "′": "'",      # PRIME
    "″": '"',      # DOUBLE PRIME
    "ʼ": "’",  # MODIFIER LETTER APOSTROPHE -> right single quotation mark
    "∗": "*",      # ASTERISK OPERATOR
    "⋅": "·",  # DOT OPERATOR -> middle dot
    "∙": "·",  # BULLET OPERATOR -> middle dot
    "‧": "·",  # HYPHENATION POINT -> middle dot
    "∕": "/",      # DIVISION SLASH
    "⁄": "/",      # FRACTION SLASH
    "∶": ":",      # RATIO
    "∣": "|",      # DIVIDES
    "․": ".",      # ONE DOT LEADER
}
# Spaces of other widths: a space, with the original width (the advance is kept).
for _c in list(range(0x2000, 0x200B)) + [0x202F, 0x205F, 0x3000]:
    COMPAT[chr(_c)] = " "

SOFT_HYPHEN = "­"
ZWJ = "‍"


def joins(c):
    """True if c renders as part of the cluster before it."""
    o = ord(c)
    return (unicodedata.category(c) in ("Mn", "Me")
            or 0xFE00 <= o <= 0xFE0F or 0xE0100 <= o <= 0xE01EF       # variation selectors
            or 0x1F3FB <= o <= 0x1F3FF                                 # emoji skin tones
            or 0xE0020 <= o <= 0xE007F)                                # emoji tag sequences


def clusters(text):
    """The clusters of text (already normalized), as strings."""
    out, i, n = [], 0, len(text)
    while i < n:
        j = i + 1
        while j < n:
            if joins(text[j]):
                j += 1
            elif text[j] == ZWJ and j + 1 < n and (cp1252(text[j - 1]) is None
                                                    or cp1252(text[j + 1]) is None):
                j += 2          # an emoji sequence; between two letters it is dropped
            else:
                break
        out.append(text[i:j])
        i = j
    return out


def cp1252(s):
    try:
        return s.encode("cp1252")
    except UnicodeEncodeError:
        return None


def math_letter(c):
    """(ascii, kind, bold, italic) for a plain letter or digit of the Mathematical
    Alphanumeric Symbols block (or U+210E, the italic h), else None. kind is the
    Liberation kind: Serif, Sans or Mono."""
    o = ord(c)
    if not (0x1D400 <= o <= 0x1D7FF or o == 0x210E):
        return None
    name = unicodedata.name(c, "")
    if any(w in name for w in ("SCRIPT", "FRAKTUR", "DOUBLE-STRUCK")):
        return None
    base = unicodedata.normalize("NFKC", c)
    if len(base) != 1 or not ("A" <= base <= "Z" or "a" <= base <= "z" or "0" <= base <= "9"):
        return None                     # Greek letters, dotless i/j, ...
    kind = "Sans" if "SANS-SERIF" in name else "Mono" if "MONOSPACE" in name else "Serif"
    return base, kind, "BOLD" in name, "ITALIC" in name or o == 0x210E


def classify(text, at_end=False):
    """[(cluster, how, data, variant)] for a run's text: how is "text", "drop" or
    "glyph"; data the windows-1252 bytes ("text"); variant (kind, bold, italic) for a
    mathematical letter, else None. at_end: the run ends a line (a final soft hyphen
    is then the hyphen Chromium draws at the break)."""
    text = unicodedata.normalize("NFC", text)
    cl = clusters(text)
    out = []
    for k, c in enumerate(cl):
        first = c[0]
        if c in "\t\n\r":
            out.append((c, "text", b" ", None))
            continue
        if first == SOFT_HYPHEN and len(c) == 1:
            if at_end and k == len(cl) - 1:
                out.append((c, "text", b"-", None))
            else:
                out.append((c, "drop", b"", None))
            continue
        if len(c) == 1 and unicodedata.category(first) == "Cf":
            out.append((c, "drop", b"", None))
            continue
        b = cp1252(c)
        if b is not None:
            out.append((c, "text", b, None))
            continue
        # a windows-1252 character asking for text presentation (VS15) is that
        # character; any other mark or selector changes its look: a glyph
        if len(c) == 2 and c[1] == "\ufe0e" and cp1252(first) is not None:
            out.append((c, "text", cp1252(first), None))
            continue
        if len(c) == 1 and first in COMPAT:
            out.append((c, "text", COMPAT[first].encode("cp1252"), None))
            continue
        m = math_letter(first) if len(c) == 1 else None
        if m is not None:
            out.append((c, "text", m[0].encode("ascii"), m[1:]))
            continue
        out.append((c, "glyph", b"", None))
    return out


def glyph_spans(items):
    """{index of an item: (text, number of glyphs, index of the first)} for each run of "glyph" items of
    classify(), dropped items inside a run included in its text: the run is measured
    and drawn as Chromium shaped it (joiners, marks and contextual forms of a script
    such as Arabic apply across the run), not character by character. Keyed by every
    glyph item of the run."""
    out, i, n = {}, 0, len(items)
    while i < n:
        if items[i][1] != "glyph":
            i += 1
            continue
        j = last = i
        while j < n and items[j][1] in ("glyph", "drop"):
            if items[j][1] == "glyph":
                last = j
            j += 1
        run = items[i:last + 1]
        span = ("".join(c for c, _, _, _ in run), sum(1 for it in run if it[1] == "glyph"), i)
        for k in range(i, last + 1):
            if items[k][1] == "glyph":
                out[k] = span
        i = last + 1
    return out
