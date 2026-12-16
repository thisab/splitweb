"""Differential test: libsplitweb (C) against the Python reference describer.

Usage: python3 libsplitweb/tests/differential.py SW_DESCRIBE DIR... [--mutations N] [--show K]

Each file in DIR is a fuzz-format input (tests/fuzz_decoder.c): byte 0 and byte 1
select the session, the rest is a server-to-client stream. For every input, and for
N random mutations of each (seeded, reproducible), the Python description is compared
with the C description, which must be identical. By default the C side is a session
(milestone 2.5b) and the descriptions are complete; with --decoder it is the decoder
alone and the Python description is first reduced with the C filter for the checks the
decoder leaves to the session. Both sides decode DEFLATE images at completion (D-133);
the reference's whole-stream server checks are filtered (tests/reference_only.py, D-131). A Python exception is reported as a defect of
the reference.
"""
import argparse
import random
import resource
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from reference_only import filter_reference  # noqa: E402
from splitweb.protocol import Session, describe_stream  # noqa: E402

FEATURES = {0: [], 1: [1, 2], 2: [1, 2, 3, 4, 5, 7, 8, 9, 10, 11, 12, 13], 3: [3]}


def session_for(hdr0, hdr1, session):
    """Mirror of sw_fuzz_params and sw_fuzz_session in tests/describe.c."""
    budget = hdr1 & 0x80
    extra = {}
    if session:
        if hdr1 & 0x40:
            extra.update(image_budget=4096, max_images=16)
        if hdr1 & 0x20:
            extra["palette"] = 16
        if hdr1 & 0x10:
            extra["faces"] = {1: (True, {}), 2: (False, {13: None, 16: None})}
    return Session("s2c", preamble=bool(hdr0 & 1), max_message=4096,
                   charset=((hdr0 >> 1) & 7) % 6 + 1, pixel_format=((hdr0 >> 4) & 3) + 1,
                   features=FEATURES[(hdr0 >> 6) & 3],
                   document_budget=200 if budget else 0,
                   viewport=(800, 600) if budget else None, **extra)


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


# Each sw_describe run gets bounded address space and CPU time, so a defect that allocates
# without bound fails that run instead of exhausting the host (the checker's largest
# legitimate block is one decoded_size, below 4 GiB, which it maps lazily: describe.c).
AS_CAP = 9 << 29            # 4.5 GiB
CPU_CAP = 60


def limits():
    resource.setrlimit(resource.RLIMIT_AS, (AS_CAP, AS_CAP))
    resource.setrlimit(resource.RLIMIT_CPU, (CPU_CAP, CPU_CAP))


def run_c(exe, data, session):
    with tempfile.NamedTemporaryFile(suffix=".in") as f:
        f.write(data)
        f.flush()
        r = subprocess.run([exe] + (["--session"] if session else []) + [f.name],
                           capture_output=True, timeout=30, preexec_fn=limits)
    if r.returncode != 0:
        raise RuntimeError(f"sw_describe exit {r.returncode}")
    return r.stdout.decode("utf-8", "surrogateescape")


def run_py(exe, data, session):
    text, _ = filter_reference(describe_stream(data[2:], session_for(data[0], data[1], session)))
    if session:
        return text
    r = subprocess.run([exe, "--filter"], input=text.encode("utf-8", "surrogateescape"),
                       capture_output=True, timeout=30, preexec_fn=limits)
    if r.returncode != 0:
        raise RuntimeError("filter failed")
    return r.stdout.decode("utf-8", "surrogateescape")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("exe")
    ap.add_argument("dirs", nargs="+")
    ap.add_argument("--mutations", type=int, default=0)
    ap.add_argument("--show", type=int, default=3)
    ap.add_argument("--decoder", action="store_true", help="the decoder alone (2.5a)")
    a = ap.parse_args()
    rng = random.Random(20261205)
    files = sorted(p for d in a.dirs for p in Path(d).iterdir() if p.is_file())
    stats = {"inputs": 0, "equal": 0, "mismatch": 0, "py_exception": 0}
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
            c_text = run_c(a.exe, data, not a.decoder)
            try:
                p_text = run_py(a.exe, data, not a.decoder)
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
