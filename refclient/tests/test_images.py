"""Unit tests for the 0.4 image codec checks (PROTOCOL.md 4.6, 9.4.3)."""
import pathlib
import sys
import unittest
import zlib

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))

from splitweb import images as IMG  # noqa: E402

VECTORS = pathlib.Path(__file__).resolve().parents[2] / "protocol" / "vectors"


class InflateTests(unittest.TestCase):
    def test_exact_output(self):
        data = bytes(range(256)) * 4
        self.assertEqual(IMG.inflate_bounded(zlib.compress(data), len(data)), (data, None))

    def test_output_is_bounded(self):
        # 64 MiB of zeros compress to about 64 KiB; decoding must stop just past decoded_size.
        bomb = zlib.compress(bytes(64 << 20), 9)
        out, err = IMG.inflate_bounded(bomb, 100)
        self.assertIsNone(out)
        self.assertEqual(err, "the output exceeds decoded_size 100")

    def test_short_output(self):
        self.assertEqual(IMG.inflate_bounded(zlib.compress(bytes(10)), 12),
                         (None, "the stream ends after 10 of 12 bytes"))

    def test_truncated(self):
        z = zlib.compress(bytes(range(200)))
        self.assertEqual(IMG.inflate_bounded(z[:-6], 200)[1],
                         "the stream is truncated (no end of stream)")

    def test_adler_mismatch(self):
        z = bytearray(zlib.compress(bytes(50)))
        z[-1] ^= 1
        self.assertEqual(IMG.inflate_bounded(bytes(z), 50)[1], "the Adler-32 does not match")

    def test_trailing_bytes(self):
        self.assertEqual(IMG.inflate_bounded(zlib.compress(bytes(8)) + b"\0", 8)[1],
                         "bytes follow the end of the stream")

    def test_header(self):
        self.assertEqual(IMG.deflate_header_problems(zlib.compress(b"x")), [])
        self.assertTrue(IMG.deflate_header_problems(b"\x78\x9d" + bytes(5)))  # FCHECK wrong
        self.assertTrue(IMG.deflate_header_problems(b"\x78\xbb" + bytes(9)))  # FDICT set
        self.assertTrue(IMG.deflate_header_problems(b"\x79\x9c" + bytes(5)))  # CM 9


class JpegTests(unittest.TestCase):
    def test_minimum_and_markers(self):
        self.assertEqual(IMG.jpeg_structure(b"\0\0", 1, 1), (None, ["JPEG does not start with SOI"]))
        self.assertEqual(IMG.JPEG_MIN_SIZE, 136)
        self.assertEqual(IMG.DEFLATE_MIN_SIZE, 7)

    def test_codec_names(self):
        self.assertEqual([IMG.codec_name(c) for c in (0, 1, 2)], ["RAW", "DEFLATE", "JPEG"])


if __name__ == "__main__":
    unittest.main()
