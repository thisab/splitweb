"""Placeholder diagnostic snapshots (C2h h3): check them, or regenerate them on request.

Usage (from the repository root):
  python3 refclient/tests/gen_diag.py            check every snapshot; exit 1 on a difference
  python3 refclient/tests/gen_diag.py --write    rewrite the expected .jsonl files
  python3 refclient/tests/gen_diag.py --record-s11
                                                 rebuild diag/S11_codecs.bin from the S11 scene
                                                 (client-win32/tests/gen_scenes.py), then --write

Snapshots are never rewritten by the tests. Inputs: vectors 73 and 80, and a recorded stream
of synthetic scene S11 (all four placeholder reasons and an unregistered image). The stream is
kept as recorded so that the snapshot does not depend on the host's zlib.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient"))
sys.path.insert(0, str(ROOT / "protocol" / "tools"))

import vecasm  # noqa: E402
from splitweb import diag  # noqa: E402
from splitweb import protocol as P  # noqa: E402

DIR = Path(__file__).resolve().parent / "diag"
VECTORS = ROOT / "protocol" / "vectors"
S11_BIN = DIR / "S11_codecs.bin"
S11_FEATURES = [2, 3, 9, 10, 11, 12]


def s11_session():
    # as gen_scenes.check_stream decodes S11: RGB555, preamble, 64 KiB frames
    return P.Session("s2c", True, 65536, 1, 2, 256, S11_FEATURES)


def vector(name):
    def load():
        src = (VECTORS / f"{name}.vec").read_text(encoding="ascii")
        return vecasm.assemble(src), P.Session.from_meta(vecasm.read_meta(src))
    return load


INPUTS = {
    "73_zero_budget": vector("73_zero_budget"),
    "80_placeholder": vector("80_placeholder"),
    "S11_codecs": lambda: (S11_BIN.read_bytes(), s11_session()),
}


def produce(name) -> str:
    data, session = INPUTS[name]()
    return diag.to_jsonl(diag.diagnose(data, session))


def record_s11():
    sys.path.insert(0, str(ROOT / "client-win32" / "tests"))
    import gen_scenes
    data, _ = gen_scenes.scene_codecs(gen_scenes.Shots())
    S11_BIN.write_bytes(bytes(data))


def main(argv):
    if "--record-s11" in argv:
        record_s11()
        argv = argv + ["--write"]
    bad = 0
    for name in INPUTS:
        path = DIR / f"{name}.jsonl"
        text = produce(name)
        if "--write" in argv:
            path.write_text(text, encoding="ascii", newline="\n")
            print(f"wrote {path.relative_to(ROOT)}")
        elif not path.exists() or path.read_text(encoding="ascii") != text:
            print(f"{name}: differs from {path.relative_to(ROOT)}")
            bad += 1
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
