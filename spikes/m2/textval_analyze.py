"""Milestone 2 text validation: analysis.

Question 1 (server-side positioning accuracy): can the server derive each character's
position from the font file it selected, a run origin and the protocol's 26.6 rules,
without measuring every character with the JS walker?

Ground truth: the walker's Range.getClientRects position of every character.
Models, each starting from a run origin and accumulating advances read from the actual
Liberation font file (hmtx, unhinted), scaled by a font size model:
  css      the computed font-size as reported by getComputedStyle
  fx       truncated to 26.6
  key      truncated to 1/100 px in single precision, then to 26.6 (the size Chromium
           was found to use)
and a position model:
  float  positions accumulated in floating point (no protocol quantization)
  fxadv  each advance quantized to 26.6, then accumulated (a naive server)
  fxpos  positions accumulated in floating point, each quantized to 26.6; the advances
         sent are differences of quantized positions (PROTOCOL.md 2.4)
Origins: the walker's first character (isolates the advance model), and the DOMSnapshot
text box origin (the server's real pipeline, no walker at all).

Every run is classified before statistics, so that error sources stay separate:
  extraction   transformed or zoomed ancestor, vertical writing, measured positions
               that go backwards, text the snapshot and the walker disagree on
  font         the element's font is not a mapped Liberation face (icon fonts)
  fallback     a character missing from the selected face, or Chromium reports another
               platform font for the element
  shaping      combining marks, right-to-left or complex-script characters
  spacing      text-align: justify (letter-/word-spacing are modeled)
  transform    text-transform: capitalize, small caps
  clean        none of the above: residual drift is the model's own error (rounding)

Usage: .venv/bin/python spikes/m2/textval_analyze.py   (reads spikes/out/m2/*.json)
Writes spikes/out/m2/report.json and prints a summary.
"""
import json
import math
import struct
import subprocess
import unicodedata
from collections import Counter, defaultdict
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "out" / "m2"
SITES = ["wikipedia", "hn", "github", "g1", "discourse"]
MODELS = ["float", "fxadv", "fxpos"]


def f32(v):
    return struct.unpack("<f", struct.pack("<f", v))[0]


SIZE_MODELS = {
    "css": lambda s: s,
    "fx": lambda s: math.floor(s * 64) / 64,
    "key": lambda s: math.floor(f32(int(f32(f32(s) * 100)) / 100) * 64) / 64,
}


# ---------------------------------------------------------------- fonts

class TTF:
    """Minimal reader: units per em, cmap (formats 4 and 12) and advance widths."""

    def __init__(self, path):
        d = open(path, "rb").read()
        tables = {}
        for i in range(struct.unpack(">H", d[4:6])[0]):
            tag, _, off, ln = struct.unpack(">4sIII", d[12 + 16 * i:28 + 16 * i])
            tables[tag.decode("latin-1")] = off
        self.upem = struct.unpack(">H", d[tables["head"] + 18:tables["head"] + 20])[0]
        nh = struct.unpack(">H", d[tables["hhea"] + 34:tables["hhea"] + 36])[0]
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


def liberation_files():
    out = subprocess.run(["fc-list", ":", "file", "postscriptname"], capture_output=True, text=True).stdout
    files = {}
    for line in out.splitlines():
        if "Liberation" in line and "Narrow" not in line:
            path, ps = line.split(": :postscriptname=")
            files[ps.strip()] = path.strip()
    return files


FILES = liberation_files()
_cache = {}


def face_for(fam, weight, style):
    """The face Chromium selects for a computed style (font matching, CSS Fonts 4 §5.2):
    Liberation has 400 and 700 only, so weights >= 600 select Bold."""
    first = fam.split(",")[0].strip().strip('"\'')
    if not first.startswith("Liberation "):
        return None, None
    base = "Liberation" + first.split()[1]
    bold = int(weight) >= 600
    italic = style in ("italic",) or style.startswith("oblique")
    suffix = ("Bold" if bold else "") + ("Italic" if italic else "")
    ps = base + ("-" + suffix if suffix else "")
    if ps not in _cache:
        _cache[ps] = TTF(FILES[ps])
    return ps, _cache[ps]


# ---------------------------------------------------------------- classification

def px(v):
    try:
        return float(v.replace("px", ""))
    except ValueError:
        return 0.0    # "normal"


def needs_shaping(ch):
    c = ord(ch)
    if unicodedata.combining(ch) or unicodedata.category(ch) in ("Mn", "Me", "Cf"):
        return True
    if unicodedata.bidirectional(ch) in ("R", "AL"):
        return True
    return 0x0900 <= c <= 0x0DFF or 0x0E00 <= c <= 0x0FFF or 0x1000 <= c <= 0x109F or 0xAC00 <= c <= 0xD7AF


def transformed(text, tt):
    if tt == "uppercase":
        return text.upper()
    if tt == "lowercase":
        return text.lower()
    return text


def model(origin, advances):
    """Positions of each character under the three models, in px."""
    out = {m: [] for m in MODELS}
    f, a = origin, round(origin * 64)
    for adv in advances:
        out["float"].append(f)
        out["fxpos"].append(round(f * 64) / 64)
        out["fxadv"].append(a / 64)
        f += adv
        a += round(adv * 64)
    return out


def device(v):
    """PROTOCOL.md 2.3 rounding of a px value given in 1/64 steps."""
    return (round(v * 64) + 32) >> 6


def analyze_run(run, el, fonts, size_model="key"):
    """Classify one walker run and compute its drift under each model."""
    text = run["t"]
    if el["tx"] or el["wm"] != "horizontal-tb":
        return "extraction", "transformed ancestor or vertical writing", None
    if any(b < a - 0.01 for a, b in zip(run["xs"], run["xs"][1:])):
        return "extraction", "positions go backwards", None
    ps, face = face_for(el["fam"], el["wt"], el["st"])
    if face is None:
        return "font", el["fam"].split(",")[0], None
    if el["dir"] == "rtl" or any(needs_shaping(c) for c in text):
        return "shaping", "complex script or combining mark", None
    if el["tt"] == "capitalize" or el["fv"] not in ("normal", ""):
        return "transform", f"{el['tt']} / {el['fv']}", None
    glyph_text = transformed(text, el["tt"])
    if len(glyph_text) != len(text):
        return "transform", "case mapping changes length", None
    advs = []
    ls, wsp = px(el["ls"]), px(el["wsp"])
    for ch in glyph_text:
        a = face.advance(ord(ch), SIZE_MODELS[size_model](el["sz"]))
        if a is None:
            return "fallback", f"U+{ord(ch):04X} not in {ps}", None
        advs.append(a + ls + (wsp if ch == " " else 0))
    used = [f for f in (fonts if isinstance(fonts, list) else [])]
    others = [f["familyName"] for f in used if not f["familyName"].startswith("Liberation")]
    if others:
        return "fallback", "platform font " + others[0], None
    if el["al"] == "justify":
        return "spacing", "text-align: justify", None
    pos = model(run["xs"][0], advs)
    drift = {m: max(abs(p - x) for p, x in zip(pos[m], run["xs"])) for m in MODELS}
    meas_dev = [device(x) for x in run["xs"]]
    mism = sum(1 for p, d in zip(pos["fxpos"], meas_dev) if device(p) != d)
    return "clean", ps, {"drift": drift, "dev_mismatch": mism, "n": len(text)}


# ---------------------------------------------------------------- snapshot pipeline

def snapshot_pipeline(data, size_model="key"):
    """Origins from DOMSnapshot text boxes, matched to walker runs by geometry and text.
    Returns per-box origin error and full-pipeline drift (fxpos model)."""
    props = data["props"]
    idx = {p: i for i, p in enumerate(props)}
    by_y = defaultdict(list)
    for r in data["runs"]:
        by_y[round(r["y"])].append(r)
    res = {"boxes": 0, "matched": 0, "origin_err": [], "drift": [], "text_mismatch": 0, "worst": []}
    for b in data["boxes"]:
        t = b["t"].strip()
        x, y, w, h = b["b"]
        if not t or w <= 0:
            continue
        res["boxes"] += 1
        st = b["st"]
        fam, wt, sty = st[idx["font-family"]], st[idx["font-weight"]], st[idx["font-style"]]
        sz = SIZE_MODELS[size_model](px(st[idx["font-size"]]))
        lead = len(b["t"]) - len(b["t"].lstrip())
        # Several runs can share a position (stacked carousel slides): the candidate must
        # also have the same text.
        want = b["t"][lead:].rstrip().replace("\xa0", " ").lower()
        cand = None
        for dy in (0, -1, 1):
            for r in by_y.get(round(y) + dy, []):
                for j, xx in enumerate(r["xs"]):
                    if abs(xx - x) < 0.6 and abs(r["y"] - y) < 2:
                        got = r["t"][j:j + len(want)].lower()
                        if got and want.startswith(got):
                            cand = (r, j)
                            break
                if cand:
                    break
            if cand:
                break
        if not cand:
            continue
        r, j = cand
        res["matched"] += 1
        res["origin_err"].append(r["xs"][j] - x)
        ps, face = face_for(fam, wt, sty)
        if face is None or sz <= 0:
            continue
        ls, wsp = px(st[idx["letter-spacing"]]), px(st[idx["word-spacing"]])
        body = b["t"][lead:].rstrip()
        n = min(len(body), len(r["t"]) - j)
        if n < 2 or st[idx["text-align"]] == "justify" or any(needs_shaping(c) for c in body):
            continue
        advs = []
        ok = True
        for k in range(n):
            if r["t"][j + k] != (" " if body[k].isspace() else body[k]) and r["t"][j + k].lower() != body[k].lower():
                res["text_mismatch"] += 1
                ok = False
                break
            a = face.advance(ord(body[k]), sz)
            if a is None:
                ok = False
                break
            advs.append(a + ls + (wsp if body[k] == " " else 0))
        if not ok:
            continue
        pos = model(x, advs)["fxpos"]
        d = max(abs(p - m) for p, m in zip(pos, r["xs"][j:j + n]))
        res["drift"].append(d)
        res["worst"].append((d, body[:50], ps, sz))
    res["worst"] = sorted(res["worst"], reverse=True)[:5]
    return res


# ---------------------------------------------------------------- statistics

def pct(vals, p):
    if not vals:
        return None
    s = sorted(vals)
    return s[min(len(s) - 1, math.ceil(p / 100 * len(s)) - 1)]


def main():
    report = {}
    for slug in SITES:
        f = OUT / f"{slug}.json"
        if not f.exists():
            continue
        data = json.loads(f.read_text())
        els, fonts = data["els"], data["fonts"]
        cats, reasons, clean = Counter(), defaultdict(Counter), []
        chars_by_cat = Counter()
        lines = defaultdict(list)
        for r in data["runs"]:
            el = els[r["e"]]
            cat, why, m = analyze_run(r, el, fonts.get(str(r["e"])))
            cats[cat] += 1
            chars_by_cat[cat] += len(r["t"])
            reasons[cat][why if cat != "clean" else "ok"] += 1
            key = (el["blk"], round(r["y"] * 2) / 2)
            lines[key].append((cat, m, r, el))
        # per line: a line is clean if all its runs are clean
        line_drift = {mname: [] for mname in MODELS}
        worst = []
        dev_mism = dev_total = 0
        clean_lines = 0
        for key, items in lines.items():
            if any(c != "clean" for c, *_ in items):
                continue
            clean_lines += 1
            for mname in MODELS:
                line_drift[mname].append(max(m["drift"][mname] for _, m, _, _ in items))
            for _, m, r, el in items:
                dev_mism += m["dev_mismatch"]
                dev_total += m["n"]
                worst.append((m["drift"]["fxpos"], m["drift"]["fxadv"], r["t"][:60], el["fam"].split(",")[0], el["sz"], el["wt"]))
        worst.sort(reverse=True)
        sweep = {}
        for sm in SIZE_MODELS:
            per = {mname: [] for mname in MODELS}
            for key, items in lines.items():
                if any(c != "clean" for c, *_ in items):
                    continue
                ms = [analyze_run(r, el, fonts.get(str(r["e"])), sm)[2] for _, _, r, el in items]
                for mname in MODELS:
                    per[mname].append(max(m["drift"][mname] for m in ms))
            sweep[sm] = {mname: {"max": max(v) if v else None, "p95": pct(v, 95)} for mname, v in per.items()}
        snap = snapshot_pipeline(data)
        rep = {
            "runs": sum(cats.values()), "lines": len(lines), "clean_lines": clean_lines,
            "categories": dict(cats), "chars_by_category": dict(chars_by_cat),
            "reasons": {c: dict(v.most_common(4)) for c, v in reasons.items()},
            "line_drift": {mname: {"max": max(v) if v else None, "p95": pct(v, 95), "p50": pct(v, 50),
                                   "over_half_px": sum(1 for x in v if x > 0.5), "over_1px": sum(1 for x in v if x > 1)}
                           for mname, v in line_drift.items()},
            "device_mismatch": [dev_mism, dev_total],
            "size_model_sweep": sweep,
            "worst_clean": worst[:5],
            "snapshot": {"boxes": snap["boxes"], "matched": snap["matched"], "text_mismatch": snap["text_mismatch"],
                         "origin_abs_max": max(map(abs, snap["origin_err"])) if snap["origin_err"] else None,
                         "origin_nonzero": sum(1 for e in snap["origin_err"] if abs(e) > 1e-6),
                         "drift_runs": len(snap["drift"]), "drift_max": max(snap["drift"]) if snap["drift"] else None,
                         "drift_p95": pct(snap["drift"], 95), "worst": snap["worst"]},
            "meta": data["meta"],
        }
        report[slug] = rep
        ld = rep["line_drift"]
        print(f"== {slug}: runs {rep['runs']} lines {rep['lines']} clean lines {clean_lines} cats {dict(cats)}")
        for mname in MODELS:
            print(f"   {mname:6} line drift max {ld[mname]['max']:.4f} p95 {ld[mname]['p95']:.4f} >0.5px {ld[mname]['over_half_px']} >1px {ld[mname]['over_1px']}")
        print(f"   device px mismatch (fxpos) {dev_mism}/{dev_total}")
        for sm, v in sweep.items():
            print(f"   size model {sm:4}: " + "  ".join(f"{mn} max {v[mn]['max']:.4f} p95 {v[mn]['p95']:.4f}" for mn in MODELS))
        s = rep["snapshot"]
        print(f"   snapshot: boxes {s['boxes']} matched {s['matched']} origin max {s['origin_abs_max']} nonzero {s['origin_nonzero']} "
              f"drift runs {s['drift_runs']} max {s['drift_max']} p95 {s['drift_p95']} text mismatch {s['text_mismatch']}")
        print("   reasons", {c: dict(v) for c, v in rep["reasons"].items() if c != "clean"})
        for w in worst[:3]:
            print("   worst", w)
    (OUT / "report.json").write_text(json.dumps(report, indent=1, ensure_ascii=False))


if __name__ == "__main__":
    main()
