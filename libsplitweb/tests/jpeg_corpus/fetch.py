#!/usr/bin/env python3
"""Fetch the g6 JPEG study corpus from Wikimedia Commons (host tool; C2g plan §8, U10).

    fetch.py OUTDIR            download what is missing, verify every SHA-256 in MANIFEST.tsv
    fetch.py OUTDIR --record   first fetch: also (re)write MANIFEST.tsv from Commons metadata

The image list is corpus.tsv (id, class, file name, attribution note). For each file the
script reads the Commons API: the original URL, size and MIME type, the Artist field and the
licence template on the file description page. A file whose page carries neither CC0
(`cc-zero`) nor a `PD-` template is refused. Originals are stored unchanged as
OUTDIR/orig/<id>.<ext>; they are never committed. Without --record, a recorded SHA-256 that
differs from the downloaded file is an error.
"""
import datetime
import hashlib
import html
import json
import os
import re
import sys
import time
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
API = "https://commons.wikimedia.org/w/api.php"
UA = "splitweb-jpeg-study/1.0 (corpus fetch for a codec fidelity study)"
COLUMNS = ["id", "class", "file", "page_url", "original_url", "author", "attribution_note",
           "licence", "width", "height", "mime", "bytes", "sha256", "retrieved"]


def get(url, tries=4):
    for k in range(tries):
        try:
            req = urllib.request.Request(url, headers={"User-Agent": UA})
            with urllib.request.urlopen(req, timeout=120) as r:
                return r.read()
        except urllib.error.HTTPError as e:
            if e.code != 429 or k == tries - 1:
                raise
            wait = e.headers.get("Retry-After", "")
            time.sleep(int(wait) if wait.isdigit() else 120 * (k + 1))
    raise RuntimeError("unreachable")


def api(**params):
    params["format"] = "json"
    return json.loads(get(API + "?" + urllib.parse.urlencode(params)))


def read_list():
    rows = []
    with open(os.path.join(HERE, "corpus.tsv"), encoding="utf-8") as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            i, c, name, note = (line.rstrip("\n").split("\t") + [""])[:4]
            rows.append({"id": i, "class": c, "file": name, "attribution_note": note})
    return rows


def licence_of(wikitext):
    """The licence templates of a description page: CC0 or PD-* only."""
    found = []
    for m in re.finditer(r"\{\{\s*([^{}|]+?)\s*(\|[^{}]*)?\}\}", wikitext):
        name, args = m.group(1).strip(), m.group(2) or ""
        if name.lower() in ("cc-zero", "cczero", "cc0"):
            found.append("CC0 1.0")
        elif name.lower() == "self" and re.search(r"\|\s*(cc-zero|cczero|cc0)\s*(\||$)", args, re.I):
            found.append("CC0 1.0 (self)")
        elif name.startswith("PD-"):
            found.append("{{" + name + "}}")
    return sorted(set(found))


def metadata(rows):
    out = {}
    for k in range(0, len(rows), 10):
        part = rows[k:k + 10]
        d = api(action="query", prop="imageinfo|revisions", iiprop="url|size|mime|extmetadata",
                iiextmetadatafilter="Artist", rvprop="content", rvslots="main",
                titles="|".join("File:" + r["file"] for r in part))["query"]
        norm = {n["to"]: n["from"] for n in d.get("normalized", [])}
        for p in d["pages"].values():
            title = norm.get(p["title"], p["title"])[5:]
            if "imageinfo" not in p:
                raise SystemExit("missing on Commons: " + title)
            ii = p["imageinfo"][0]
            em = ii.get("extmetadata") or {}     # an empty list when no field is set
            artist = em.get("Artist", {}).get("value", "") if isinstance(em, dict) else ""
            artist = re.sub(r"\s+", " ", re.sub("<[^>]+>", "", html.unescape(artist))).strip()
            text = p["revisions"][0]["slots"]["main"]["*"]
            out[title] = {"original_url": ii["url"], "width": ii["width"], "height": ii["height"],
                          "mime": ii["mime"], "author": artist, "licence": licence_of(text),
                          "page_url": ii["descriptionurl"]}
        time.sleep(2)
    return out


def ext_of(mime):
    return {"image/jpeg": ".jpg", "image/tiff": ".tif"}[mime]


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def main():
    outdir = sys.argv[1]
    record = "--record" in sys.argv[2:]
    orig = os.path.join(outdir, "orig")
    os.makedirs(orig, exist_ok=True)
    rows = read_list()
    man_path = os.path.join(HERE, "MANIFEST.tsv")
    recorded = {}
    if os.path.exists(man_path):
        with open(man_path, encoding="utf-8") as f:
            head = f.readline().rstrip("\n").split("\t")
            for line in f:
                v = dict(zip(head, line.rstrip("\n").split("\t")))
                recorded[v["id"]] = v
    if not record and not recorded:
        raise SystemExit("no MANIFEST.tsv: run with --record for the first fetch")
    meta = metadata(rows) if record else {}
    today = datetime.date.today().isoformat()
    result = []
    for r in rows:
        if record:
            m = meta[r["file"]]
            if not m["licence"]:
                raise SystemExit("no CC0 or PD template: %s %s" % (r["id"], r["file"]))
            r.update(m)
            r["licence"] = "; ".join(m["licence"])
        else:
            r = dict(recorded[r["id"]])
        path = os.path.join(orig, r["id"] + ext_of(r["mime"]))
        if not os.path.exists(path):
            data = get(r["original_url"])
            with open(path + ".part", "wb") as f:
                f.write(data)
            os.replace(path + ".part", path)
            print("fetched", r["id"], len(data), "bytes", flush=True)
            time.sleep(15)          # one original at a time, slowly (Wikimedia rate limits)
            r["retrieved"] = today
        digest = sha256(path)
        if not record and digest != r["sha256"]:
            raise SystemExit("SHA-256 mismatch: %s" % r["id"])
        if record:
            r["sha256"] = digest
            r["bytes"] = str(os.path.getsize(path))
            r["retrieved"] = recorded.get(r["id"], {}).get("retrieved") or r.get("retrieved", today)
        result.append(r)
    if record:
        with open(man_path, "w", encoding="utf-8") as f:
            f.write("\t".join(COLUMNS) + "\n")
            for r in result:
                f.write("\t".join(str(r.get(c, "")) for c in COLUMNS) + "\n")
    print("ok: %d files verified" % len(result))


if __name__ == "__main__":
    main()
