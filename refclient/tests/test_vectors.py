"""Conformance of the refclient codec against protocol/vectors, plus rule tests.

Run from the repo root: python3 -m unittest discover -s refclient/tests -v
"""
import random
import struct
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient"))
sys.path.insert(0, str(ROOT / "protocol" / "tools"))

import vecasm  # noqa: E402
from splitweb import protocol as P  # noqa: E402

VECTORS = sorted((ROOT / "protocol" / "vectors").glob("*.vec"))


def session_of(vec: Path) -> P.Session:
    return P.Session.from_meta(vecasm.read_meta(vec.read_text(encoding="ascii")))


def doc(cost=0, revision=1):
    return {"op": P.BEGIN_DOCUMENT, "revision": revision, "width": 800 * 64, "height": 600 * 64,
            "background": (255, 255, 255), "flags": 0, "cost": cost, "url": b"", "title": b""}


def rect(oid, order=None):
    return {"op": P.RECT, "object_id": oid, "parent_id": 0, "paint_order": order or oid,
            "header_flags": 0, "clip": None, "bounds": (0, 0, 640, 640), "flags": 0,
            "fill": (0, 0, 0), "borders": [(0, 0, (0, 0, 0))] * 4}


def end(count, revision=1):
    return {"op": P.END_DOCUMENT, "revision": revision, "object_count": count, "build_ms": 0}


def stream(*msgs):
    return b"".join(m if isinstance(m, bytes) else P.encode_frame(m) for m in msgs)


def run(data, direction="s2c", **kw):
    return P.decode_stream(data, P.Session(direction, **kw))


def all_problems(result):
    _, frames, problems = result
    return problems + [p for f in frames for p in f.problems]


def hello(*entries):
    return {"op": P.HELLO, "tlvs": [P.encode_tlv(t, v) for t, v in entries]}


BASIC_HELLO = [(P.T_VIEWPORT, {"width": 800, "height": 600}),
               (P.T_PIXEL_FORMATS, {"formats": [P.RGB565]}),
               (P.T_CHARSETS, {"charsets": [1]}),
               (P.T_LIMITS, {"max_message": 65536, "document_budget": 0, "max_images": 1024,
                             "image_budget": 1 << 20, "decode_reserve": 0,
                             "max_encoded": 1 << 20, "max_decoded": 1 << 20})]


class VectorTests(unittest.TestCase):
    def test_vectors_exist(self):
        self.assertGreaterEqual(len(VECTORS), 20)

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
                got = P.describe_stream(data, session_of(vec))
                want = vec.with_suffix(".txt").read_text(encoding="utf-8")
                self.assertEqual(want, got)

    def test_incremental_decoding(self):
        """StreamDecoder fed in pieces finds the same frames and problems as one feed."""
        def summary(pre, frames, problems):
            return (pre, problems, [(f.offset, f.op, f.msg, f.problems, f.skipped) for f in frames])
        for vec in VECTORS:
            data = vec.with_suffix(".bin").read_bytes()
            want = summary(*P.decode_stream(data, session_of(vec)))
            for step in (1, 5, 64):
                with self.subTest(vector=vec.name, step=step):
                    d = P.StreamDecoder(session_of(vec))
                    frames = []
                    for i in range(0, len(data), step):
                        frames += d.feed(data[i:i + step])
                    problems = d.finish()
                    self.assertEqual(want, summary(d.pre, frames, problems))

    def test_reencode_roundtrip(self):
        """Decoding a valid stream and encoding it again gives the same bytes."""
        checked = 0
        for vec in VECTORS:
            s = session_of(vec)
            data = vec.with_suffix(".bin").read_bytes()
            pre, frames, problems = P.decode_stream(data, s)
            if problems or any(f.problems or f.msg is None for f in frames):
                continue  # negative vectors, or skipped messages
            with self.subTest(vector=vec.name):
                out = b""
                if pre is not None:
                    if s.direction == "c2s":
                        out += P.client_preamble(pre["major"], pre["minor"])
                    else:
                        out += P.server_preamble(pre["status"], pre["major"], pre["minor"],
                                                 pre.get("reason", b""))
                out += b"".join(P.encode_frame(f.msg) for f in frames)
                self.assertEqual(data, out)
                checked += 1
        self.assertGreaterEqual(checked, 12)


class FramingTests(unittest.TestCase):
    def test_header_layout(self):
        frame = P.encode_frame({"op": P.PING, "token": 0x01020304})
        self.assertEqual(frame, struct.pack("<IH", 4, 0x0001) + bytes([4, 3, 2, 1]))

    def test_preambles(self):
        self.assertEqual(P.client_preamble(1, 0), b"SPWB\x01\x00\x00\x00")
        self.assertEqual(P.server_preamble(1, 1, 0, reason=b"no"), b"SPWB\x01\x00\x01\x00\x02\x00no")
        self.assertEqual(P.client_preamble(), b"SPWB\x00\x05\x00\x00")   # this codec is 0.5

    def test_short_payload_is_fatal(self):
        data = struct.pack("<IH", 2, P.PING) + b"\0\0" + P.encode_frame({"op": P.PING, "token": 1})
        _, frames, problems = run(data)
        self.assertEqual(len(frames), 1)
        self.assertIn("too short", frames[0].problems[0])
        self.assertTrue(any("not processed" in p for p in problems))

    def test_trailing_bytes_are_reported(self):
        data = struct.pack("<IH", 5, P.PING) + b"\0" * 5
        _, frames, _ = run(data)
        self.assertTrue(any("trailing" in p for p in frames[0].problems))

    def test_wrong_direction(self):
        _, frames, _ = run(P.encode_frame({"op": P.BACK}), "s2c")
        self.assertIn("not valid in direction", frames[0].problems[0])

    def test_frame_after_fatal_error(self):
        data = stream({"op": P.ERROR, "code": 6, "fatal": 1, "subject": 0, "message": b""},
                      {"op": P.PING, "token": 1})
        _, frames, _ = run(data)
        self.assertIn("frame after a fatal error (the connection is closed)", frames[1].problems)


class HandshakeEndTests(unittest.TestCase):
    """§6.4 and §7.1: before HELLO_ACK the server may end the session with a fatal ERROR."""

    @staticmethod
    def err(code, fatal):
        return {"op": P.ERROR, "code": code, "fatal": fatal, "subject": 0, "message": b"x"}

    def first(self, *msgs, direction="s2c"):
        pre = P.server_preamble() if direction == "s2c" else P.client_preamble()
        return run(pre + stream(*msgs), direction, preamble=True)

    def test_fatal_unsupported_capability_ends_the_session(self):
        result = self.first(self.err(3, 1))
        self.assertEqual(all_problems(result), [])

    def test_fatal_violation_codes_end_the_session(self):
        for code in (1, 2, 9):          # a violation in the client's first frame (§7.1)
            with self.subTest(code=code):
                self.assertEqual(all_problems(self.first(self.err(code, 1))), [])

    def test_frame_after_the_fatal_error_is_still_reported(self):
        _, frames, _ = self.first(self.err(3, 1), {"op": P.PING, "token": 1})
        self.assertIn("frame after a fatal error (the connection is closed)", frames[1].problems)

    def test_non_fatal_error_first_is_reported(self):
        _, frames, _ = self.first(self.err(7, 0))
        self.assertIn("first frame must be HELLO_ACK or a fatal ERROR", frames[0].problems)

    def test_unsupported_capability_marked_non_fatal_is_reported(self):
        _, frames, _ = self.first(self.err(3, 0))
        self.assertIn("first frame must be HELLO_ACK or a fatal ERROR", frames[0].problems)
        self.assertIn("UNSUPPORTED_CAPABILITY must have fatal=1", frames[0].problems)

    def test_other_first_frame_is_reported(self):
        _, frames, _ = self.first({"op": P.PING, "token": 1})
        self.assertIn("first frame must be HELLO_ACK or a fatal ERROR", frames[0].problems)

    def test_without_preamble_no_handshake_rule(self):
        _, frames, _ = run(stream({"op": P.PING, "token": 1}))
        self.assertFalse(any("first frame" in p for p in frames[0].problems))

    def test_client_first_frame_stays_strict(self):
        _, frames, _ = self.first({"op": P.CLIENT_ERROR, "code": 1, "fatal": 1, "subject": 0,
                                   "message": b""}, direction="c2s")
        self.assertIn("first frame must be HELLO", frames[0].problems)


class FixedPointTests(unittest.TestCase):
    def test_round_half_up_both_signs(self):
        self.assertEqual([P.fx_round(v) for v in (32, 31, -32, -33, 96, -96)], [1, 0, 0, -1, 2, -1])

    def test_exact_decimal(self):
        self.assertEqual([P.fmt_fx(v) for v in (64, 1, -1, -96, 853)],
                         ["1", "0.015625", "-0.015625", "-1.5", "13.328125"])

    def test_accumulated_rounding_error_is_bounded(self):
        """§2.4: every device origin is within 1/2 px of the exact origin."""
        rnd = random.Random(7)
        for _ in range(200):
            o = rnd.randrange(-6400, 64000)
            exact, device = o, P.fx_round(o)
            for _ in range(rnd.randrange(1, 200)):
                a = rnd.randrange(0, 1500)
                exact += a
                device += P.fx_round(exact) - P.fx_round(exact - a)   # d[i] per §2.4
                self.assertLessEqual(abs(device * 64 - exact), 32)

    def test_vecasm_rejects_inexact_fx(self):
        with self.assertRaises(vecasm.AsmError):
            vecasm.assemble("fx 0.01")


class CharsetTests(unittest.TestCase):
    def test_windows_1252_undefined_bytes(self):
        for b in (0x81, 0x8D, 0x8F, 0x90, 0x9D):
            self.assertTrue(P.text_problems(bytes([0x41, b]), 1, "t"))
        self.assertFalse(P.text_problems(b"Caf\xe9 \x80 \x96", 1, "t"))

    def test_controls_forbidden_everywhere(self):
        for cs in P.CHARSETS:
            with self.subTest(charset=cs):
                self.assertTrue(P.text_problems(b"a\x09", cs, "t"))
                self.assertTrue(P.text_problems(b"a\x7f", cs, "t"))

    def test_c1_controls_in_iso_charsets(self):
        self.assertTrue(P.text_problems(b"\x85", 4, "t"))
        self.assertTrue(P.text_problems(b"\x9f", 5, "t"))
        self.assertFalse(P.text_problems(b"\x85\x9f", 3, "t"))          # cp850: printable

    def test_utf8_c1_and_invalid(self):
        self.assertTrue(P.text_problems("a\u0085".encode(), P.UTF8, "t"))
        self.assertTrue(P.text_problems(b"a\xc3", P.UTF8, "t"))
        self.assertTrue(P.text_problems(b"\xed\xa0\x80", P.UTF8, "t"))   # surrogate
        self.assertFalse(P.text_problems("ação ✓".encode(), P.UTF8, "t"))

    def test_character_count(self):
        self.assertEqual(P.char_count("ação ✓".encode(), P.UTF8), 6)
        self.assertEqual(P.char_count("ação".encode("cp850"), 3), 4)

    def test_quoting_per_charset(self):
        self.assertEqual(P.q(b"\xb0\xdb", 2), '"░█"')                  # cp437
        self.assertEqual(P.q(b"\xa4", 5), '"€"')                       # iso-8859-15
        self.assertEqual(P.q(b"\xa4", 4), '"¤"')                       # iso-8859-1
        self.assertEqual(P.q(b"a\x81", 1), '"a\\x81"')
        self.assertEqual(P.q(b"a\xff\xc2\x85", P.UTF8), '"a\\xff\\u{0085}"')

    def test_utf8_char_count_mismatch(self):
        t = {"op": P.TEXT, "object_id": 1, "parent_id": 0, "paint_order": 1, "header_flags": 0,
             "clip": None, "font_id": 1, "color": (0, 0, 0), "x": 0, "baseline": 0, "flags": 0,
             "char_count": 2, "text": "ç".encode(), "advances": [64, 64]}
        font = {"op": P.DEFINE_FONT, "font_id": 1, "face_id": 1, "size": 1024, "strike": 0, "decoration": 0}
        probs = all_problems(run(stream(doc(32 + 2 + 8), font, t, end(1)), charset=P.UTF8))
        self.assertIn("char_count 2 but the text has 1 characters", probs)


class PixelFormatTests(unittest.TestCase):
    def test_stride_and_cost(self):
        self.assertEqual([P.image_stride(3, f) for f in (1, 2, 3, 4)], [4, 8, 8, 12])
        self.assertEqual(P.image_cost(3, 2, P.PAL8), 64 + 8)
        self.assertEqual(P.image_cost(1, 1, P.RGB888), 64 + 4)

    def image(self, fmt, w, h, data, **kw):
        reg = {"op": P.REGISTER_IMAGE, "image_id": 1, "width": w, "height": h, "format": fmt,
               "codec": P.IMG.RAW, "decoded_size": len(data),
               "encoded_size": len(data)}
        return all_problems(run(stream(doc(), reg, {"op": P.IMAGE_DATA, "image_id": 1, "offset": 0,
                                                    "data": data}, end(0)), pixel_format=fmt, **kw))

    def test_valid_images(self):
        self.assertEqual(self.image(P.PAL8, 1, 1, b"\x05\0\0\0", palette=16), [])
        self.assertEqual(self.image(P.RGB565, 1, 1, b"\xff\xff\0\0"), [])
        self.assertEqual(self.image(P.RGB888, 1, 1, b"\xff\xff\xff\0"), [])

    def test_pal8_index_outside_palette(self):
        self.assertIn("image 1: PAL8 index 16 at (0,0) outside the 16-entry palette",
                      self.image(P.PAL8, 1, 1, b"\x10\0\0\0", palette=16))

    def test_rgb555_top_bit_and_padding(self):
        probs = self.image(P.RGB555, 1, 1, b"\x00\x80\x00\x01")
        self.assertIn("image 1: padding not 0 in row 0", probs)
        self.assertIn("image 1: RGB555 pixel (0,0) has bit 15 set", probs)

    def test_reserved_formats_cannot_be_offered(self):
        for fmt in (5, 6, 7, 0x30):
            with self.subTest(fmt=fmt):
                h = hello(*BASIC_HELLO[:1], (P.T_PIXEL_FORMATS, {"formats": [fmt]}), *BASIC_HELLO[2:])
                self.assertTrue(any("pixel format" in p for p in all_problems(run(P.encode_frame(h), "c2s"))))
        h = hello(*BASIC_HELLO[:1], (P.T_PIXEL_FORMATS, {"formats": [0x75, P.RGB565]}), *BASIC_HELLO[2:])
        self.assertEqual(all_problems(run(P.encode_frame(h), "c2s")), [])   # platform-specific

    def test_pal8_needs_palette(self):
        h = hello(*BASIC_HELLO[:1], (P.T_PIXEL_FORMATS, {"formats": [P.PAL8]}), *BASIC_HELLO[2:])
        self.assertIn("PIXEL_FORMATS lists PAL8 but PALETTE is missing",
                      all_problems(run(P.encode_frame(h), "c2s")))


class CompatibilityTests(unittest.TestCase):
    def test_tlv_encode_parse_roundtrip(self):
        font = {"face_id": 4, "style": 2, "flags": 0, "charset": P.UTF8, "family": b"Mono",
                "strikes": [{"size": 12, "ascent": 640, "descent": 192, "table": 2,
                             "advances": {0x41: 448, 0x2713: 512}}]}
        entries = BASIC_HELLO + [(P.T_FONT, font), (P.T_PALETTE, {"colors": [(1, 2, 3)]}),
                                 (P.T_PEER_INFO, {"name": b"t", "platform": b"p"}),
                                 (P.T_FEATURES, {"features": [1, 3]})]
        for t, v in entries:
            with self.subTest(tlv=P.TLV_NAMES[t]):
                got, extra = P.parse_tlv(t, P.encode_tlv(t, v)["raw"])
                self.assertEqual(extra, 0)
                for k in v:
                    if k != "strikes":
                        self.assertEqual(got[k], v[k])
        self.assertEqual(all_problems(run(P.encode_frame(hello(*entries)), "c2s")), [])

    def test_required_tlvs(self):
        probs = all_problems(run(P.encode_frame(hello(*BASIC_HELLO[:2])), "c2s"))
        self.assertIn("required TLV CHARSETS missing", probs)
        self.assertIn("required TLV LIMITS missing", probs)

    def test_duplicate_tlv(self):
        probs = all_problems(run(P.encode_frame(hello(*BASIC_HELLO, BASIC_HELLO[0])), "c2s"))
        self.assertIn("TLV VIEWPORT appears more than once", probs)

    def test_platform_and_experimental_tlvs_ignored(self):
        h = hello(*BASIC_HELLO)
        h["tlvs"] += [{"type": 0x7042, "raw": b"x"}, {"type": 0x9000, "raw": b""}]
        self.assertEqual(all_problems(run(P.encode_frame(h), "c2s")), [])

    def test_undefined_tlv_and_extra_bytes_are_violations(self):
        h = hello(*BASIC_HELLO)
        h["tlvs"][3]["raw"] += b"\x01\x02"
        h["tlvs"] += [{"type": 0x0042, "raw": b"x"}]
        self.assertEqual(all_problems(run(P.encode_frame(h), "c2s")),
                         ["TLV LIMITS has 2 bytes after its fields", "TLV type 0x0042 is not defined"])

    def test_platform_message_skipped_inside_document(self):
        data = stream(doc(32), struct.pack("<IH", 2, 0xF123) + b"ab", rect(1), end(1))
        _, frames, problems = run(data)
        self.assertEqual(all_problems((None, frames, problems)), [])
        self.assertEqual(frames[1].skipped, "skipped (platform-specific or experimental)")

    def test_undefined_message_fails(self):
        for op in (0x0000, 0x0a01, 0x0501, 0x7001, 0x8502, 0xEFFF):
            with self.subTest(op=hex(op)):
                _, frames, _ = run(struct.pack("<IH", 0, op))
                self.assertIn("UNSUPPORTED_MESSAGE", frames[0].problems[0])

    def test_no_unimplemented_messages(self):
        self.assertEqual(P.UNIMPLEMENTED_OPS, {})

    def test_draw_mask_without_masks_is_a_violation(self):
        m = {"op": P.DRAW_MASK, "object_id": 1, "parent_id": 0, "paint_order": 1,
             "header_flags": 0, "clip": None, "image_id": 1, "color": (0, 0, 0),
             "dest": (0, 0, 64, 64)}
        for feats, bad in (((), True), ((P.F_MASKS,), False)):
            with self.subTest(features=feats):
                _, frames, _ = run(stream(doc(32), m, end(1)), features=feats)
                self.assertEqual("DRAW_MASK without the MASKS feature" in frames[1].problems, bad)

    def test_exact_version_match(self):
        for major, minor in ((0, 1), (0, 0), (0, 2), (0, 3), (1, 0), (1, 1)):
            with self.subTest(version=(major, minor)):
                ok = (major, minor) == P.VERSION
                _, _, problems = P.decode_stream(P.client_preamble(major, minor),
                                                 P.Session("c2s", preamble=True))
                self.assertEqual(not problems, ok)
                _, _, problems = P.decode_stream(P.server_preamble(0, major, minor),
                                                 P.Session("s2c", preamble=True))
                self.assertEqual(not problems, ok)

    def test_hello_ack_sets_session(self):
        ack = {"op": P.HELLO_ACK, "session_id": 1, "max_message": 65536, "ping_interval": 10,
               "charset": P.UTF8, "pixel_format": P.RGB888,
               "tlvs": [P.encode_tlv(P.T_FEATURES, {"features": [P.F_SEMANTIC]})]}
        s = P.Session("s2c", preamble=True)
        P.decode_stream(P.server_preamble(0) + P.encode_frame(ack), s)
        self.assertEqual((s.charset, s.pixel_format, s.features), (P.UTF8, P.RGB888, {P.F_SEMANTIC}))

    def test_features_gate_messages(self):
        sem = {"op": P.SEMANTIC_TEXT, "object_id": 1, "parent_id": 0, "paint_order": 1,
               "header_flags": 0, "clip": None, "bounds": (0, 0, 64, 64), "flags": 0,
               "visual_id": 0, "text": b"x"}
        data = stream(doc(33), sem, end(1))
        self.assertIn("SEMANTIC_TEXT without the SEMANTIC_TEXT feature", all_problems(run(data)))
        self.assertEqual(all_problems(run(data, features=[P.F_SEMANTIC])), [])

    def test_feature_registry(self):
        h = hello(*BASIC_HELLO, (P.T_FEATURES, {"features": [5]}))
        self.assertEqual(all_problems(run(P.encode_frame(h), "c2s")), [])
        for bad, why in ((6, "feature 6 is reserved"), (14, "feature 14 is reserved"),
                         (0, "feature 0 is invalid")):
            h = hello(*BASIC_HELLO, (P.T_FEATURES, {"features": [bad]}))
            self.assertIn(why, all_problems(run(P.encode_frame(h), "c2s")))
        h = hello(*BASIC_HELLO, (P.T_FEATURES, {"features": [7, 8, 9, 10, 11, 12, 0x8001]}))
        self.assertEqual(all_problems(run(P.encode_frame(h), "c2s")), [])
        h = hello(*BASIC_HELLO, (P.T_FEATURES, {"features": [7, 7, 10]}))
        self.assertEqual(all_problems(run(P.encode_frame(h), "c2s")), [
            "feature DOWNLOADS listed twice", "feature MASKS_2BPP without MASKS, which it requires"])

    def test_coverage_formats_are_not_pixel_formats(self):
        h = hello(*BASIC_HELLO[:1], (P.T_PIXEL_FORMATS, {"formats": [P.RGB565, 8]}), *BASIC_HELLO[2:])
        self.assertEqual(all_problems(run(P.encode_frame(h), "c2s")),
                         ["pixel format MASK1 is coverage, not a pixel format"])

    def test_unknown_error_code_follows_fatal_field(self):
        e = {"op": P.ERROR, "code": 99, "fatal": 0, "subject": 0, "message": b""}
        self.assertIn("error code 99 is not defined (handled as fatal=0)", all_problems(run(stream(e))))


class LimitTests(unittest.TestCase):
    def test_refused_image_draws_placeholder(self):
        reg = {"op": P.REGISTER_IMAGE, "image_id": 1, "width": 10, "height": 10, "format": P.PAL8,
               "codec": P.IMG.RAW, "decoded_size": 120, "encoded_size": 120}
        draw = {"op": P.DRAW_IMAGE, "object_id": 1, "parent_id": 0, "paint_order": 1,
                "header_flags": 0, "clip": None, "image_id": 1, "dest": (0, 0, 640, 640)}
        result = run(stream(doc(32), reg, draw, end(1)), image_budget=183)
        probs = all_problems(result)
        self.assertEqual(len(probs), 1)
        self.assertIn("CACHE_OVERFLOW", probs[0])
        notes = [n for f in result[1] for n in f.notes]
        self.assertIn('note: image 1 was refused: the client draws "Image cache full"', notes)
        self.assertEqual(all_problems(run(stream(doc(32), reg, draw, end(1)), image_budget=184)),
                         ["image 1 drawn before all its data arrived",
                          "image 1 is incomplete at END_DOCUMENT"])

    def test_document_cost(self):
        t = {"op": P.TEXT, "text": b"abc", "char_count": 3, "advances": [1, 2, 3]}
        self.assertEqual(P.document_cost(t), 32 + 3 + 12)
        self.assertEqual(P.document_cost(dict(t, advances=None)), 32 + 3)

    def test_document_budget(self):
        data = stream(doc(64), rect(1), rect(2), end(2))
        self.assertEqual(all_problems(run(data, document_budget=64)), [])
        self.assertTrue(any("DOCUMENT_OVERFLOW" in p for p in all_problems(run(data, document_budget=63))))

    def test_message_too_large(self):
        data = P.encode_frame({"op": P.PING, "token": 0})
        self.assertEqual(all_problems(run(data, max_message=10)), [])
        self.assertTrue(any("MESSAGE_TOO_LARGE" in p for p in all_problems(run(data, max_message=9))))

    def test_font_id_limit(self):
        f = {"op": P.DEFINE_FONT, "font_id": 65, "face_id": 1, "size": 64, "strike": 0, "decoration": 0}
        self.assertIn("font_id 65 outside 1-64", all_problems(run(stream(doc(), f, end(0)))))


class ReferenceFixTests(unittest.TestCase):
    """Regressions for the reference defects found by differential testing against
    libsplitweb (D-061, D-063, D-074)."""

    def register(self, data_size, w=2, h=2, fmt=P.RGB555):
        return {"op": P.REGISTER_IMAGE, "image_id": 1, "width": w, "height": h, "format": fmt,
                "codec": P.IMG.RAW, "decoded_size": data_size,
                "encoded_size": data_size}

    def image_run(self, data_size, data):
        chunk = {"op": P.IMAGE_DATA, "image_id": 1, "offset": 0, "data": data}
        return all_problems(run(stream(doc(), self.register(data_size), chunk, end(0)),
                                pixel_format=P.RGB555))

    def test_short_data_size_does_not_crash(self):
        # 2x2 RGB555: stride 4, so stride*height is 8. A 2-byte image used to raise
        # IndexError in the pixel check.
        probs = self.image_run(2, b"\x00\x00")
        self.assertIn("decoded_size 2 != stride*height 8", probs)
        self.assertFalse(any("bit 15" in p or "padding" in p for p in probs))

    def test_long_data_size_skips_pixel_checks(self):
        probs = self.image_run(12, b"\xff\xff" * 6)
        self.assertIn("decoded_size 12 != stride*height 8", probs)
        self.assertFalse(any("bit 15" in p or "padding" in p for p in probs))

    def test_pixel_checks_still_run_on_a_consistent_image(self):
        probs = self.image_run(8, b"\x00\x80\x00\x00" * 2)
        self.assertIn("image 1: RGB555 pixel (0,0) has bit 15 set", probs)

    def test_text_uses_the_charset_in_force_on_arrival(self):
        ack = {"op": P.HELLO_ACK, "session_id": 1, "max_message": 65536, "ping_interval": 10,
               "charset": 1,          # windows-1252
               "pixel_format": P.PAL8, "tlvs": []}
        before = dict(doc(), title="\u00e7".encode("utf-8"))
        after = dict(doc(revision=2), title=b"\xe7")
        data = stream(before, end(0), ack, after, end(0, revision=2))
        text = P.describe_stream(data, P.Session("s2c", charset=P.UTF8))
        titles = [l for l in text.splitlines() if l.startswith("  title: ")]
        self.assertEqual(titles, ['  title: "\u00e7"', '  title: "\u00e7"'])

    def test_font_outside_1_64_is_not_defined(self):
        # D-074: an out-of-range DEFINE_FONT is reported and defines nothing (§8.2), so
        # a TEXT that uses its id has an undefined font (§9.3).
        for fid in (0, 65, 0xFFFF):
            f = {"op": P.DEFINE_FONT, "font_id": fid, "face_id": 1, "size": 1024, "strike": 0,
                 "decoration": 0}
            t = {"op": P.TEXT, "object_id": 1, "parent_id": 0, "paint_order": 1,
                 "header_flags": 0, "clip": None, "font_id": fid, "color": (0, 0, 0), "x": 0,
                 "baseline": 0, "flags": 0, "char_count": 1, "text": b"a", "advances": [64]}
            probs = all_problems(run(stream(doc(32 + 1 + 4), f, t, end(1))))
            self.assertIn(f"font_id {fid} outside 1-64", probs)
            self.assertIn(f"font_id {fid} not defined in this session", probs)

    def test_font_inside_1_64_is_defined(self):
        f = {"op": P.DEFINE_FONT, "font_id": 64, "face_id": 1, "size": 1024, "strike": 0,
             "decoration": 0}
        t = {"op": P.TEXT, "object_id": 1, "parent_id": 0, "paint_order": 1, "header_flags": 0,
             "clip": None, "font_id": 64, "color": (0, 0, 0), "x": 0, "baseline": 0, "flags": 0,
             "char_count": 1, "text": b"a", "advances": [64]}
        self.assertEqual(all_problems(run(stream(doc(32 + 1 + 4), f, t, end(1)))), [])

    def test_empty_chunk_reported_without_registration(self):
        chunk = {"op": P.IMAGE_DATA, "image_id": 7, "offset": 0, "data": b""}
        probs = all_problems(run(stream(doc(), chunk, end(0))))
        self.assertIn("empty IMAGE_DATA chunk", probs)
        self.assertIn("IMAGE_DATA for image 7, which was never registered", probs)
        self.assertLess(probs.index("empty IMAGE_DATA chunk"),
                        probs.index("IMAGE_DATA for image 7, which was never registered"))


if __name__ == "__main__":
    unittest.main()


class ScrollTests(unittest.TestCase):
    """§10.9 in the reference client: where it scrolls to (device pixels, clamped)."""

    def positions(self, name):
        vec = next((ROOT / "protocol" / "vectors").glob(name + "_*.vec"))
        import vecasm
        src = vec.read_text(encoding="ascii")
        d = P.StreamDecoder(P.Session.from_meta(vecasm.read_meta(src)))
        data, out, pos = vecasm.assemble(src), [], 0
        while pos + 6 <= len(data):     # one frame at a time: the position after each
            end = pos + 6 + struct.unpack_from("<I", data, pos)[0]
            for f in d.feed(data[pos:end]):
                out.append((P.NAMES.get(f.op), d.checker.position))
            pos = end
        return out

    def test_initial_applies_at_end_document(self):
        pos = self.positions("40")
        self.assertEqual(pos[2], ("SCROLL_TO", None))        # not before END_DOCUMENT
        self.assertEqual(pos[3], ("END_DOCUMENT", (0, 800)))
        self.assertEqual(pos[5], ("END_DOCUMENT", (0, 0)))    # the next document: its top

    def test_fragment_url_only_and_stale(self):
        pos = [p for _, p in self.positions("41")]
        self.assertEqual(pos[0], None)                        # before any document: ignored
        self.assertEqual(pos[3], (0, 1200))
        self.assertEqual(pos[4], (0, 1200))                   # URL_ONLY keeps the position
        self.assertEqual(pos[5], (0, 2401))                   # 2400.5 rounds up (2.3)
        self.assertEqual(pos[7], (0, 0))                      # document 2 starts at its top
        self.assertEqual(pos[8], (0, 0))                      # stale: ignored
        self.assertEqual(pos[9], (0, 0))                      # not yet seen: ignored

    def test_clamp(self):
        pos = self.positions("43")
        self.assertEqual(pos[2], ("END_DOCUMENT", (0, 600)))
        self.assertEqual(pos[3], ("SCROLL_TO", (0, 201)))

    def test_invalid_never_applies(self):
        pos = [p for _, p in self.positions("42")]
        self.assertTrue(all(p in (None, (0, 0)) for p in pos), pos)


def region(oid, kind, action, flags=0, target=1, text=b""):
    return {"op": P.INTERACTIVE_REGION, "object_id": oid, "parent_id": 0, "paint_order": oid,
            "header_flags": 0, "clip": None, "bounds": (0, 0, 640, 640), "kind": kind,
            "action": action, "flags": flags, "target_node": target, "text": text}


class InteractionTests(unittest.TestCase):
    """0.5 rules (§9.1, §9.5, §10.3, §10.9-§10.11) beyond what one vector isolates."""
    F = [P.F_SCROLL, P.F_INTERACTION]

    def test_crlf_never_joins_a_sequence(self):
        # a truncated utf-8 sequence before CR LF stays invalid once the pair is removed
        self.assertTrue(P.entered_text_problems(b"a\xc3\r\n\xa9", P.UTF8, "t", True))
        self.assertEqual(P.entered_text_problems(b"caf\xc3\xa9\r\nx", P.UTF8, "t", True), [])
        self.assertEqual(P.entered_text_problems(b"a\r\nb", 1, "t", False),
                         ["t: line break without MULTILINE"])

    def test_restore_keeps_the_position(self):
        doc2 = dict(doc(revision=2), flags=P.DOC_SAME_PAGE, height=700 * 64)
        restore = {"op": P.SCROLL_TO, "revision": 2, "x": 0, "y": 0, "reason": 2, "flags": 0, "url": b""}
        frag = {"op": P.SCROLL_TO, "revision": 1, "x": 0, "y": 500 * 64, "reason": 1, "flags": 0, "url": b""}
        d = P.StreamDecoder(P.Session("s2c", features=self.F, viewport=(800, 600)))
        d.feed(stream(dict(doc(), height=2000 * 64), end(0), frag))
        self.assertEqual(d.checker.position, (0, 500))
        d.feed(stream(doc2, restore, end(0, 2)))
        self.assertEqual(d.checker.position, (0, 100))        # kept, clamped to 700 - 600
        self.assertEqual(d.finish(), [])

    def test_experimental_kind_and_values_total_skip_faulty(self):
        big = b"a" * 1024
        data = stream(doc(cost=32 * 3 + 3 + 1025 + 1024), region(1, 0x80, 1, 0xFFFF, 9, b"exp"),
                      region(2, P.TEXT_INPUT, 2, 0, 2, b"a" * 1025), region(3, P.TEXT_INPUT, 2, 0, 3, big),
                      end(3))
        probs = all_problems(run(data, features=self.F))
        self.assertEqual(probs, ["text longer than 1024 bytes"])  # experimental: any flags and action
        self.assertIn("kind 128 region without INTERACTION",
                      all_problems(run(stream(doc(cost=35), region(1, 0x80, 1, 0, 0, b"exp"), end(1)))))

    def test_result_counts_only_valid_results(self):
        res = lambda seq, o, rev: {"op": P.INTERACTION_RESULT, "seq": seq, "outcome": o, "flags": 0,
                                   "revision": rev}
        # the second document follows a faulty result: REFRESHED needs a document since the
        # previous valid result, and the faulty one does not reset that count
        doc2 = dict(doc(revision=2), flags=P.DOC_SAME_PAGE)
        data = stream(doc(), end(0), res(1, 0, 1), doc2, end(0, 2), res(2, 9, 2), res(3, 1, 2))
        self.assertEqual(all_problems(run(data, features=self.F)), ["outcome 9 is reserved"])
