"""Liberation fonts as metric-compatible substitutes for the client's faces (D-091).

The server maps every page font to Liberation Sans, Serif or Mono in Chromium, so the
character advances Chromium uses are those of the Liberation files installed here. This
module reads those files (the TrueType reader of the M2 text validation spike) and
computes advances, ascent and the client face of each run.

Size model (M2 spike, "key"): Chromium truncates the computed font size to 1/100 px in
single precision; the advances follow from that size and the font's unhinted widths.
"""
import math
import struct
import subprocess

FAMILY_FOR = {"Sans": "Arial", "Serif": "Times New Roman", "Mono": "Courier New"}


def f32(v):
    return struct.unpack("<f", struct.pack("<f", v))[0]


def size_key(css_px):
    """The font size Chromium uses for a computed size, in px (multiple of 1/64)."""
    return math.floor(f32(int(f32(f32(css_px) * 100)) / 100) * 64) / 64


class TTF:
    """Minimal reader: units per em, hhea ascent and descent, cmap (formats 4 and 12) and
    advance widths."""

    def __init__(self, path):
        with open(path, "rb") as f:
            d = f.read()
        tables = {}
        for i in range(struct.unpack(">H", d[4:6])[0]):
            tag, _, off, ln = struct.unpack(">4sIII", d[12 + 16 * i:28 + 16 * i])
            tables[tag.decode("latin-1")] = off
        self.upem = struct.unpack(">H", d[tables["head"] + 18:tables["head"] + 20])[0]
        hh = tables["hhea"]
        self.ascent, self.descent = struct.unpack(">hh", d[hh + 4:hh + 8])
        nh = struct.unpack(">H", d[hh + 34:hh + 36])[0]
        h = tables["hmtx"]
        self.adv = [struct.unpack(">H", d[h + 4 * i:h + 4 * i + 2])[0] for i in range(nh)]
        self.cmap = self._cmap(d, tables["cmap"])

    @staticmethod
    def _cmap(d, base):
        best = None
        for i in range(struct.unpack(">H", d[base + 2:base + 4])[0]):
            pid, eid, off = struct.unpack(">HHI", d[base + 4 + 8 * i:base + 12 + 8 * i])
            fmt = struct.unpack(">H", d[base + off:base + off + 2])[0]
            if pid in (0, 3) and fmt in (4, 12) and (best is None or fmt == 12):
                best = (base + off, fmt)
        o, fmt = best
        m = {}
        if fmt == 12:
            for g in range(struct.unpack(">I", d[o + 12:o + 16])[0]):
                s, e, gid = struct.unpack(">III", d[o + 16 + 12 * g:o + 28 + 12 * g])
                for c in range(s, e + 1):
                    m[c] = gid + c - s
            return m
        n = struct.unpack(">H", d[o + 6:o + 8])[0] // 2
        ends = struct.unpack(f">{n}H", d[o + 14:o + 14 + 2 * n])
        p = o + 16 + 2 * n
        starts = struct.unpack(f">{n}H", d[p:p + 2 * n])
        deltas = struct.unpack(f">{n}h", d[p + 2 * n:p + 4 * n])
        ro = p + 4 * n
        offs = struct.unpack(f">{n}H", d[ro:ro + 2 * n])
        for k in range(n):
            for c in range(starts[k], ends[k] + 1):
                if c == 0xFFFF:
                    continue
                if offs[k] == 0:
                    g = (c + deltas[k]) & 0xFFFF
                else:
                    a = ro + 2 * k + offs[k] + 2 * (c - starts[k])
                    g = struct.unpack(">H", d[a:a + 2])[0]
                    g = (g + deltas[k]) & 0xFFFF if g else 0
                if g:
                    m[c] = g
        return m

    def advance(self, cp, size):
        g = self.cmap.get(cp)
        if g is None:
            return None
        return self.adv[min(g, len(self.adv) - 1)] * size / self.upem

    def ascent_px(self, size):
        """Ascent as Chromium uses it for line layout: rounded to whole pixels."""
        return round(self.ascent * size / self.upem)


class Fonts:
    """The Liberation files of this host (fontconfig) and their parsed tables."""

    STYLES = ("Sans", "Serif", "Mono")

    def __init__(self):
        out = subprocess.run(["fc-list", ":", "file", "postscriptname"], capture_output=True,
                             text=True, timeout=30).stdout
        self.files = {}
        for line in out.splitlines():
            if "Liberation" in line and "Narrow" not in line and ": :postscriptname=" in line:
                path, ps = line.split(": :postscriptname=")
                self.files[ps.strip()] = path.strip()
        self.cache = {}

    def missing(self):
        """PostScript names of the twelve faces that are not installed."""
        want = [f"Liberation{s}{'-' + v if v else ''}" for s in self.STYLES
                for v in ("", "Bold", "Italic", "BoldItalic")]
        return [w for w in want if w not in self.files]

    def face(self, family, weight, style):
        """(kind, bold, italic, TTF) for a computed font, or None if it is not Liberation
        (icon fonts the mapping leaves alone). Liberation has weights 400 and 700 only,
        so Chromium selects Bold from 600 (CSS Fonts 4, font matching)."""
        first = family.split(",")[0].strip().strip("\"'")
        if not first.startswith("Liberation "):
            return None
        kind = first.split()[1]
        if kind not in self.STYLES:
            return None
        try:
            bold = int(float(weight)) >= 600
        except ValueError:
            bold = weight == "bold"
        italic = style == "italic" or style.startswith("oblique")
        suffix = ("Bold" if bold else "") + ("Italic" if italic else "")
        ps = f"Liberation{kind}" + ("-" + suffix if suffix else "")
        if ps not in self.files:
            return None
        if ps not in self.cache:
            self.cache[ps] = TTF(self.files[ps])
        return kind, bold, italic, self.cache[ps]


def client_face(face_info, kind, bold, italic):
    """The client's face id for a Liberation face (Arial, Times New Roman, Courier New in
    the same style), the regular face of the family if the style is missing, or None."""
    fam = FAMILY_FOR[kind]
    want = (1 if bold else 0) | (2 if italic else 0)
    fallback = None
    for fid, (family, style) in sorted(face_info.items()):
        if family == fam:
            if style == want:
                return fid
            if style == 0:
                fallback = fid
    return fallback
