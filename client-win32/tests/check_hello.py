"""The client's HELLO decoded by refclient at the current protocol version (C2f f5; C2F plan 10).

Usage: python3 check_hello.py HELLO_DUMP OUTDIR

Runs HELLO_DUMP (tests/hello_dump.c) to write the client preamble and HELLO for machines
of 8, 16, 32 and 64 MiB and displays of 8 and 16 bits, decodes each with the reference
decoder (refclient/decode.py), and checks that it has no problems and that its pixel
format, features and LIMITS are the ones the client chose (the dump's manifest line).
"""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient"))
from splitweb import protocol as P  # noqa: E402


def main():
    dump, out = sys.argv[1], Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    manifest = subprocess.run([dump, str(out)], capture_output=True, text=True, check=True).stdout
    bad, n = [], 0
    for line in manifest.splitlines():
        name, *fields = line.split()
        want = dict(f.split("=", 1) for f in fields)
        r = subprocess.run([sys.executable, str(ROOT / "refclient" / "decode.py"), str(out / name),
                            "--direction", "c2s", "--preamble"], capture_output=True, text=True)
        text = r.stdout
        n += 1
        if r.returncode != 0 or not text.rstrip().endswith(" 0 problems"):
            bad.append(f"{name}: the reference decoder reports problems")
            continue
        fmt = re.search(r"formats: \[([A-Z0-9, ]+)\]", text)
        if not fmt or fmt.group(1) != P.format_name(int(want["format"])):
            bad.append(f"{name}: pixel formats {fmt.group(1) if fmt else None}")
        feats = re.search(r"features: \[([A-Z0-9_, ]*)\]", text)
        names = ", ".join(P.feature_name(int(f)) for f in want["features"].split(","))
        if not feats or feats.group(1) != names:
            bad.append(f"{name}: features {feats.group(1) if feats else None}, expected {names}")
        for k in ("max_message", "document_budget", "max_images", "image_budget", "decode_reserve",
                  "max_encoded", "max_decoded"):
            m = re.search(rf"^\s+{k}: (\d+)$", text, re.M)
            if not m or m.group(1) != want[k]:
                bad.append(f"{name}: {k} {m.group(1) if m else None}, expected {want[k]}")
        if (int(want["format"]) == P.PAL8) != ("tlv PALETTE" in text):
            bad.append(f"{name}: PALETTE present only with PAL8")
    for b in bad:
        print("FAIL:", b)
    print(f"hello: {n} HELLOs decoded by refclient {P.VERSION[0]}.{P.VERSION[1]}, {len(bad)} failures")
    return 1 if bad or n == 0 else 0


if __name__ == "__main__":
    sys.exit(main())
