#!/usr/bin/env python3
"""Analysis of a sw_bench result file (controlled decoder benchmark; D planning notes §8).

    analyze.py BENCH.TXT OUTDIR [--mhz 233]

Joins BENCH.TXT with cases.tsv (this directory: the expected hashes and what each case is) and
writes compact tables to OUTDIR, printing them as Markdown:
- cases.tsv        every case: sizes, status, hash check, workspace, cleanup, min/median/max time,
                   us per pixel, estimated cycles per pixel (us per pixel x MHz, nominal clock);
- validation.tsv   counts of hash matches, decoder status, allocator errors, live bytes;
- codecs.tsv       RAW, DEFLATE and JPEG (4:2:0 at equal quality) by size, image and format;
- subsampling.tsv  4:4:4 and 4:2:2 against 4:2:0, at equal quality and at similar encoded size;
- grey.tsv         greyscale against 4:2:0 JPEG for the achromatic image;
- formats.tsv      PAL8 against RGB555 decoding of the identical JPEG stream;
- variability.tsv  spread (max - min) / median per case, and the cases above 10 %.
The cycle figures are estimates from the nominal clock, not counted cycles.
"""
import csv
import os
import statistics as st
import sys
from collections import defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))
COLS = ["name", "fmt", "codec", "w", "h", "enc", "dec", "status", "reason", "hash", "W",
        "allocs", "frees", "live", "errors", "us_min", "us_med", "us_max", "us_px"]


def load(bench_txt):
    header, rows = [], []
    with open(bench_txt) as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            if line.startswith("#"):
                header.append(line)
                continue
            v = dict(zip(COLS, line.split()))
            for k in COLS[3:]:
                if k != "hash":
                    v[k] = float(v[k])
            # full precision (the file prints us per pixel with 4 decimals)
            v["us_px"] = v["us_med"] / (v["w"] * v["h"])
            rows.append(v)
    with open(os.path.join(HERE, "cases.tsv")) as f:
        meta = {r["name"]: r for r in csv.DictReader(f, delimiter="\t")}
    for r in rows:
        m = meta[r["name"]]
        r.update({"image": m["image"], "class": m["class"], "size": m["size"], "sub": m["sub"],
                  "q": m["q"], "match": m["match"], "sha256": m["sha256"]})
    return header, rows, meta


def write(path, head, rows):
    with open(path, "w") as f:
        f.write("\t".join(head) + "\n")
        for r in rows:
            f.write("\t".join(("%.4g" % x) if isinstance(x, float) else str(x) for x in r) + "\n")


def md(title, head, rows):
    print("\n#### " + title + "\n")
    print("| " + " | ".join(head) + " |")
    print("|" + "---|" * len(head))
    for r in rows:
        print("| " + " | ".join(("%.4g" % x) if isinstance(x, float) else str(x) for x in r) + " |")


def kind(r):
    if r["codec"] != "jpeg":
        return r["codec"]
    tag = {"4:4:4": "444", "4:2:2": "422", "4:2:0": "420", "grey": "grey"}[r["sub"]]
    return tag + ("s" if r["match"] == "s" else "")


SIZES = ["180x180", "360x360", "640x480"]


def main():
    src, out = sys.argv[1], sys.argv[2]
    mhz = float(sys.argv[sys.argv.index("--mhz") + 1]) if "--mhz" in sys.argv else 233.0
    os.makedirs(out, exist_ok=True)
    header, rows, meta = load(src)
    print("\n".join(header))
    by = {r["name"]: r for r in rows}

    # 1. validation
    ok = sum(r["hash"].startswith("ok:") for r in rows)
    vrows = [["cases", len(rows)], ["expected cases", len(meta)],
             ["hash ok", ok], ["hash BAD", len(rows) - ok],
             ["status nonzero", sum(r["status"] != 0 for r in rows)],
             ["allocator errors", int(sum(r["errors"] for r in rows))],
             ["cases with bytes live after", sum(r["live"] != 0 for r in rows)],
             ["allocations == frees (all cases)", all(r["allocs"] == r["frees"] for r in rows)],
             ["cases missing from the file", len(set(meta) - set(by))]]
    write(os.path.join(out, "validation.tsv"), ["check", "value"], vrows)
    md("Validation", ["check", "value"], vrows)

    # per case
    crow = []
    for r in rows:
        crow.append([r["name"], r["image"], r["size"], r["fmt"], kind(r), r["q"],
                     int(r["enc"]), int(r["dec"]), int(r["status"]), r["hash"], int(r["W"]),
                     int(r["allocs"]), int(r["live"]), r["us_min"], r["us_med"], r["us_max"],
                     r["us_px"], r["us_px"] * mhz])
    chead = ["name", "image", "size", "fmt", "kind", "q", "enc", "dec", "status", "hash", "W",
             "allocs", "live", "us_min", "us_med", "us_max", "us_px", "cycles_px_est"]
    write(os.path.join(out, "cases.tsv"), chead, crow)

    # 3. codecs: RAW, DEFLATE, JPEG 4:2:0 at equal quality (grey for the achromatic image)
    rrows = []
    for size in SIZES:
        for fmt in ("rgb555", "pal8"):
            sel = defaultdict(list)
            for r in rows:
                if r["size"] != size or r["fmt"] != fmt:
                    continue
                k = kind(r)
                if k in ("raw", "deflate") or (k == "420" and r["image"] != "23") or \
                        (k == "grey"):
                    sel["jpeg" if k in ("420", "grey") else k].append(r)
            line = [size, fmt]
            for k in ("raw", "deflate", "jpeg"):
                v = [r["us_px"] for r in sel[k]]
                line += [st.median(v), min(v), max(v)]
            line += [st.median([r["us_med"] for r in sel["jpeg"]]) / 1000.0]
            rrows.append(line)
    rhead = ["size", "fmt", "raw us/px med", "min", "max", "deflate us/px med", "min", "max",
             "jpeg us/px med", "min", "max", "jpeg ms med"]
    write(os.path.join(out, "codecs.tsv"), rhead, rrows)
    md("RAW, DEFLATE and JPEG (4:2:0 at q(S); greyscale for #23): us per pixel over the 5 images",
       rhead, rrows)
    irows = []
    for r0 in rows:
        if kind(r0) != "deflate":
            continue
        img, size, fmt = r0["image"], r0["size"], r0["fmt"]
        j = [r for r in rows if r["image"] == img and r["size"] == size and r["fmt"] == fmt and
             kind(r) == ("grey" if img == "23" else "420")][0]
        raw = [r for r in rows if r["image"] == img and r["size"] == size and r["fmt"] == fmt and
               kind(r) == "raw"][0]
        irows.append([img, r0["class"], size, fmt, raw["us_px"], r0["us_px"], j["us_px"],
                      int(r0["enc"]), int(j["enc"]), int(r0["dec"]), int(r0["W"]), int(j["W"]),
                      j["us_px"] / r0["us_px"]])
    ihead = ["image", "class", "size", "fmt", "raw us/px", "deflate us/px", "jpeg us/px",
             "deflate bytes", "jpeg bytes", "decoded bytes", "W deflate", "W jpeg",
             "jpeg/deflate time"]
    write(os.path.join(out, "codecs_by_image.tsv"), ihead, irows)
    md("By image (JPEG = 4:2:0 at q(S), greyscale for #23)", ihead, irows)

    # 4. subsampling
    srows = []
    for fmt in ("rgb555", "pal8"):
        for size in SIZES:
            for k, label in (("444", "4:4:4 equal q"), ("422", "4:2:2 equal q"),
                             ("444s", "4:4:4 similar size"), ("422s", "4:2:2 similar size")):
                t, b = [], []
                for img in ("02", "07", "16", "27"):
                    base = [r for r in rows if r["image"] == img and r["size"] == size and
                            r["fmt"] == fmt and kind(r) == "420"][0]
                    x = [r for r in rows if r["image"] == img and r["size"] == size and
                         r["fmt"] == fmt and kind(r) == k][0]
                    t.append(x["us_med"] / base["us_med"])
                    b.append(x["enc"] / base["enc"])
                srows.append([fmt, size, label, st.median(t), min(t), max(t), st.median(b)])
    shead = ["fmt", "size", "against 4:2:0", "time ratio med", "min", "max", "bytes ratio med"]
    write(os.path.join(out, "subsampling.tsv"), shead, srows)
    md("Chroma subsampling against 4:2:0 at q(S) (colour images 02, 07, 16, 27)", shead, srows)

    # 5. greyscale image
    grows = []
    for fmt in ("rgb555", "pal8"):
        for size in SIZES:
            g = [r for r in rows if r["image"] == "23" and r["size"] == size and r["fmt"] == fmt]
            gg = [r for r in g if kind(r) == "grey"][0]
            c = [r for r in g if kind(r) == "420"][0]
            grows.append([fmt, size, gg["us_px"], c["us_px"], gg["us_med"] / c["us_med"],
                          int(gg["enc"]), int(c["enc"]), int(gg["W"]), int(c["W"])])
    ghead = ["fmt", "size", "grey us/px", "4:2:0 us/px", "time grey/4:2:0", "grey bytes",
             "4:2:0 bytes", "W grey", "W 4:2:0"]
    write(os.path.join(out, "grey.tsv"), ghead, grows)
    md("Greyscale JPEG against colour 4:2:0 JPEG, achromatic image #23", ghead, grows)

    # 6. formats on identical streams
    frows = []
    pairs = []
    for r in rows:
        if r["codec"] == "jpeg" and r["fmt"] == "rgb555":
            p = by[r["name"][:-3] + "P8"]
            pairs.append((r, p))
    for size in SIZES:
        for k in ("444", "422", "420", "444s", "422s", "grey"):
            sel = [(a, b) for a, b in pairs if a["size"] == size and kind(a) == k]
            if not sel:
                continue
            d = [b["us_px"] - a["us_px"] for a, b in sel]
            q = [b["us_med"] / a["us_med"] for a, b in sel]
            frows.append([size, k, len(sel), st.median([a["us_px"] for a, b in sel]),
                          st.median([b["us_px"] for a, b in sel]), st.median(d), min(d), max(d),
                          st.median(q), st.median([b["W"] - a["W"] for a, b in sel])])
    fhead = ["size", "jpeg", "n", "rgb555 us/px", "pal8 us/px", "pal8-rgb555 us/px med", "min",
             "max", "time ratio med", "W pal8-rgb555"]
    write(os.path.join(out, "formats.tsv"), fhead, frows)
    md("PAL8 against RGB555 decoding of the identical JPEG stream", fhead, frows)

    # 8. variability
    spread = sorted(((r["us_max"] - r["us_min"]) / r["us_med"] if r["us_med"] else 0.0, r["name"],
                     r["us_min"], r["us_med"], r["us_max"]) for r in rows)
    vals = [s[0] for s in spread]
    vt = [["cases", len(vals)], ["spread median", st.median(vals)],
          ["spread p90", vals[int(0.9 * (len(vals) - 1))]], ["spread max", vals[-1]],
          ["cases with spread > 10 %", sum(v > 0.10 for v in vals)]]
    write(os.path.join(out, "variability.tsv"), ["measure", "value"], vt)
    md("Timing spread (max - min) / median over 5 timed decodes", ["measure", "value"], vt)
    md("Ten largest spreads", ["spread", "case", "us min", "us med", "us max"],
       [list(s) for s in spread[-10:]][::-1])


if __name__ == "__main__":
    main()
