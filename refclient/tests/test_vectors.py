"""Conformance of the refclient codec against protocol/vectors.

Run from the repo root: python3 refclient/tests/test_vectors.py -v
"""
import struct
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient"))
sys.path.insert(0, str(ROOT / "protocol" / "tools"))

import vecasm  # noqa: E402
from w9xb import protocol as P  # noqa: E402

VECTORS = sorted((ROOT / "protocol" / "vectors").glob("*.vec"))


def meta_of(vec: Path) -> dict:
    m = vecasm.read_meta(vec.read_text(encoding="ascii"))
    return {"direction": m["direction"], "preamble": m["preamble"] == "yes",
            "max_message": int(m["max_message"]), "codepage": int(m.get("codepage", 1252)),
            "cache_bytes": int(m["cache_bytes"]) if "cache_bytes" in m else None}


class VectorTests(unittest.TestCase):
    def test_vectors_exist(self):
        self.assertGreaterEqual(len(VECTORS), 5)

    def test_bin_matches_source(self):
        for vec in VECTORS:
            with self.subTest(vector=vec.name):
                built = vecasm.assemble(vec.read_text(encoding="ascii"))
                self.assertEqual(vec.with_suffix(".bin").read_bytes(), built,
                                 "run protocol/tools/vecasm.py to rebuild the .bin")

    def test_decoding_matches_expected(self):
        for vec in VECTORS:
            with self.subTest(vector=vec.name):
                data = vec.with_suffix(".bin").read_bytes()
                got = P.describe_stream(data, **meta_of(vec))
                want = vec.with_suffix(".txt").read_text(encoding="utf-8")
                self.assertEqual(want, got)

    def test_reencode_roundtrip(self):
        """Decoding a valid stream and encoding it again gives the same bytes."""
        for vec in VECTORS:
            m = meta_of(vec)
            data = vec.with_suffix(".bin").read_bytes()
            pre, frames, problems = P.decode_stream(data, m["direction"], m["preamble"],
                                                    m["max_message"], m["cache_bytes"])
            if problems or any(f.problems for f in frames):
                continue  # negative vectors
            with self.subTest(vector=vec.name):
                out = b""
                if pre is not None:
                    if m["direction"] == "c2s":
                        out += P.client_preamble(pre["version"])
                    else:
                        out += P.server_preamble(pre["status"], pre["version"], pre.get("reason", b""))
                for f in frames:
                    out += P.encode_frame(f.msg)
                self.assertEqual(data, out)


class FramingTests(unittest.TestCase):
    def test_header_layout(self):
        frame = P.encode_frame({"op": P.PING, "token": 0x01020304})
        self.assertEqual(frame, struct.pack("<IH", 4, 0x0001) + bytes([4, 3, 2, 1]))

    def test_short_payload_is_reported(self):
        data = struct.pack("<IH", 2, P.PING) + b"\0\0"
        _, frames, _ = P.decode_stream(data, "s2c", False, 65536)
        self.assertTrue(any("too short" in p for p in frames[0].problems))

    def test_trailing_bytes_are_reported(self):
        data = struct.pack("<IH", 5, P.PING) + b"\0" * 5
        _, frames, _ = P.decode_stream(data, "s2c", False, 65536)
        self.assertTrue(any("trailing" in p for p in frames[0].problems))

    def test_bad_magic(self):
        _, frames, problems = P.decode_stream(b"GET / HTTP/1.0\r\n", "c2s", True, 65536)
        self.assertEqual(frames, [])
        self.assertTrue(any("bad magic" in p for p in problems))

    def test_wrong_direction(self):
        data = P.encode_frame({"op": P.BACK})
        _, frames, _ = P.decode_stream(data, "s2c", False, 65536)
        self.assertTrue(any("not valid in direction" in p for p in frames[0].problems))


if __name__ == "__main__":
    unittest.main()
