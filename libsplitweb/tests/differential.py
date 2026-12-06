"""Differential test: libsplitweb (C) against the Python reference describer.

Usage: python3 libsplitweb/tests/differential.py SW_DESCRIBE DIR... [--mutations N] [--show K]

Each file in DIR is a fuzz-format input (tests/fuzz_decoder.c): byte 0 and byte 1
select the session, the rest is a server-to-client stream. For every input, and for
N random mutations of each (seeded, reproducible), the Python description is reduced
with the C filter for checks deferred to milestone 2.5b, and compared with the C
description. Known, documented differences (libsplitweb/README.md, "Differences from
the Python reference") are normalized before comparing and counted separately.
"""
import argparse
import random
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient"))
from splitweb.protocol import Session, describe_stream  # noqa: E402

FEATURES = {0: [], 1: [1, 2], 2: [1, 2, 3, 4, 5], 3: [3]}


def session_for(hdr0, hdr1):
    """Mirror of sw_fuzz_params in tests/describe.c."""
    budget = hdr1 & 0x80
    return Session("s2c", preamble=bool(hdr0 & 1), max_message=4096,
                   charset=((hdr0 >> 1) & 7) % 6 + 1, pixel_format=((hdr0 >> 4) & 3) + 1,
                   features=FEATURES[(hdr0 >> 6) & 3],
                   document_budget=200 if budget else 0,
                   viewport=(800, 600) if budget else None)


def mutate(data, rng):
    b = bytearray(data)
    for _ in range(rng.randint(1, 4)):
        k = rng.randrange(4)
        if k == 0 and len(b) > 2:
            b[rng.randrange(2, len(b))] = rng.randrange(256)
        elif k == 1 and len(b) > 2:
            i = rng.randrange(2, len(b))
            del b[i:i + rng.randint(1, 8)]
        elif k == 2:
            i = rng.randrange(2, len(b) + 1)
            b[i:i] = bytes(rng.randrange(256) for _ in range(rng.randint(1, 8)))
        else:
            b[rng.randrange(2)] = rng.randrange(256)
    return bytes(b)


def run_c(exe, data):
    with tempfile.NamedTemporaryFile(suffix=".in") as f:
        f.write(data)
        f.flush()
        r = subprocess.run([exe, f.name], capture_output=True, timeout=30)
    if r.returncode != 0:
        raise RuntimeError(f"sw_describe exit {r.returncode}")
    return r.stdout.decode("utf-8", "surrogateescape")


def run_py(exe, data):
    text = describe_stream(data[2:], session_for(data[0], data[1]))
    r = subprocess.run([exe, "--filter"], input=text.encode("utf-8", "surrogateescape"),
                       capture_output=True, timeout=30)
    if r.returncode != 0:
        raise RuntimeError("filter failed")
    return r.stdout.decode("utf-8", "surrogateescape")


def known_difference(c_text, p_text):
    """Return the name of a documented difference that explains the mismatch, or None."""
    cl, pl = c_text.splitlines(), p_text.splitlines()
    # 1. Python formats every frame with the session's final charset; libsplitweb uses
    #    the charset in force when the frame arrived. Only frames after a HELLO_ACK that
    #    changes the charset, or before it, can differ, and only in quoted text.
    if any(" HELLO_ACK " in l for l in cl) and len(cl) == len(pl):
        if all(a == b or ('"' in a and '"' in b and a.split('"')[0] == b.split('"')[0])
               for a, b in zip(cl, pl)):
            return "charset-at-arrival"
    # 2. libsplitweb reports an empty IMAGE_DATA chunk structurally; Python only for a
    #    registered image (registration is a 2.5b check).
    extra = [l for l in cl if l not in pl]
    missing = [l for l in pl if l not in cl]
    if extra and all("empty IMAGE_DATA chunk" in l or l.startswith("-- ") for l in extra) \
            and all(l.startswith("-- ") for l in missing):
        return "empty-chunk"
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("exe")
    ap.add_argument("dirs", nargs="+")
    ap.add_argument("--mutations", type=int, default=0)
    ap.add_argument("--show", type=int, default=3)
    a = ap.parse_args()
    rng = random.Random(20261205)
    files = sorted(p for d in a.dirs for p in Path(d).iterdir() if p.is_file())
    stats = {"inputs": 0, "equal": 0, "known": {}, "mismatch": 0, "py_exception": 0}
    shown = 0
    for path in files:
        base = path.read_bytes()
        if len(base) < 2:
            continue
        cases = [base] + [mutate(base, rng) for _ in range(a.mutations)]
        for ci, data in enumerate(cases):
            if len(data) < 2:
                continue
            stats["inputs"] += 1
            c_text = run_c(a.exe, data)
            try:
                p_text = run_py(a.exe, data)
            except Exception as e:  # the reference failing is a finding, not a C defect
                stats["py_exception"] += 1
                if shown < a.show:
                    where = e.__traceback__
                    while where.tb_next:
                        where = where.tb_next
                    what = path.name if ci == 0 else f"mutation {ci} of {path.name}"
                    print(f"python exception on {what}: {type(e).__name__}: {e} "
                          f"(in {where.tb_frame.f_code.co_name})")
                    shown += 1
                continue
            if c_text == p_text:
                stats["equal"] += 1
                continue
            k = known_difference(c_text, p_text)
            if k:
                stats["known"][k] = stats["known"].get(k, 0) + 1
                continue
            stats["mismatch"] += 1
            if shown < a.show:
                shown += 1
                print(f"--- mismatch on {path.name} (input {data.hex()[:120]}...)")
                for l in sorted(set(c_text.splitlines()) ^ set(p_text.splitlines()))[:12]:
                    side = "C " if l in c_text.splitlines() else "PY"
                    print(f"  {side} {l}")
    print(stats)
    return 1 if stats["mismatch"] else 0


if __name__ == "__main__":
    sys.exit(main())
