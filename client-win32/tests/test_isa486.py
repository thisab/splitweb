"""Tests of the 486/387 instruction allow-list (tests/isa486.py), on raw byte sequences decoded
by objdump as 32-bit code. Run from client-win32: python3 tests/test_isa486.py"""
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import isa486  # noqa: E402

RET = b"\xc3"


def run(code, extra_ranges=None):
    with tempfile.NamedTemporaryFile(suffix=".bin", delete=False) as f:
        f.write(code)
        path = f.name
    try:
        ranges = extra_ranges or [(0, len(code))]
        return isa486.check(path, ranges, lambda a, n: code[a:a + n], binary=True)
    finally:
        os.unlink(path)


def problems(code):
    return [(k, m) for _, k, m, _ in run(code)["problems"]]


# instructions beyond the 486/387, including those the old deny-list missed
BEYOND = {
    "pmaddwd (MMX)": b"\x0f\xf5\xc1",
    "pshufw (MMX extension)": b"\x0f\x70\xc1\x00",
    "psadbw (MMX extension)": b"\x0f\xf6\xc1",
    "pavgb (MMX extension)": b"\x0f\xe0\xc1",
    "pmaxsw (MMX extension)": b"\x0f\xee\xc1",
    "pminub (MMX extension)": b"\x0f\xda\xc1",
    "pextrw (MMX extension)": b"\x0f\xc5\xc1\x00",
    "pinsrw (MMX extension)": b"\x0f\xc4\xc1\x00",
    "movntq (MMX extension)": b"\x0f\xe7\x01",
    "maskmovq (MMX extension)": b"\x0f\xf7\xc1",
    "cvtps2pi (SSE)": b"\x0f\x2d\xc1",
    "cvttss2si (SSE)": b"\xf3\x0f\x2c\xc1",
    "movaps (SSE)": b"\x0f\x28\xc1",
    "vaddps (AVX, VEX)": b"\xc5\xf0\x58\xc2",
    "emms (MMX)": b"\x0f\x77",
    "movd (MMX)": b"\x0f\x6e\xc0",
    "paddb (MMX)": b"\x0f\xfc\xc1",
    "cmove (P6)": b"\x0f\x44\xc1",
    "cpuid": b"\x0f\xa2",
    "rdtsc (Pentium)": b"\x0f\x31",
    "cmpxchg8b (Pentium)": b"\x0f\xc7\x0e",
    "ud2 (P6)": b"\x0f\x0b",
    "fcomi (P6 x87)": b"\xdb\xf1",
    "fcmovb (P6 x87)": b"\xda\xc1",
    "fisttp (SSE3 x87)": b"\xdb\x0e",
    "popcnt": b"\xf3\x0f\xb8\xc1",
    "sysenter": b"\x0f\x34",
}

# 486 integer and 387 instructions, including 0F-escaped 386/486 ones
ALLOWED = {
    "mov/add/push/pop": b"\x8b\x45\xf8\x03\xc1\x50\x5b",
    "movzx, movsx": b"\x0f\xb6\xc1\x0f\xbf\xc1",
    "bswap (486)": b"\x0f\xc8",
    "cmpxchg (486)": b"\x0f\xb1\xc1",
    "xadd (486)": b"\x0f\xc1\xc1",
    "shld, shrd": b"\x0f\xa4\xc1\x03\x0f\xac\xc1\x03",
    "setne, bt": b"\x0f\x95\xc0\x0f\xa3\xc1",
    "near jcc": b"\x0f\x84\x00\x00\x00\x00",
    "rep movsd": b"\xf3\xa5",
    "imul three operands": b"\x6b\xc1\x05",
    "x87: fld1 faddp fnstsw fistp fldcw": b"\xd9\xe8\xde\xc1\xdf\xe0\xdb\x1e\xd9\x2e",
    "x87: fsin fcos fucompp (387)": b"\xd9\xfe\xd9\xff\xda\xe9",
}


class AllowList(unittest.TestCase):
    def test_beyond_486_fails(self):
        for name, code in BEYOND.items():
            with self.subTest(name):
                p = problems(code + RET)
                self.assertTrue(p, f"{name} passed the check")
                self.assertTrue(all(k in ("beyond", "unknown") for k, _ in p))

    def test_486_387_passes(self):
        for name, code in ALLOWED.items():
            with self.subTest(name):
                self.assertEqual(problems(code + RET), [])

    def test_bad_and_stray_prefix_reported(self):
        self.assertIn(("unknown", "(bad)"), problems(b"\xff\xff" + RET))
        self.assertIn(("beyond", "ud0"), problems(b"\x0f\xff" + RET))
        self.assertTrue(any(k == "unknown" for k, _ in problems(RET + b"\xf0")))  # lock, nothing

    def test_mmx_register_operand_fails(self):
        # movd mm0, eax is caught by mnemonic; an allowed mnemonic with a bad register cannot
        # be produced by objdump on 32-bit code, so classify() is checked directly
        self.assertEqual(isa486.classify("mov eax,xmm0")[0], "beyond")
        self.assertEqual(isa486.classify("mov rax,0x1")[0], "beyond")
        self.assertEqual(isa486.classify("mov cr4,eax")[0], "beyond")
        self.assertEqual(isa486.classify("mov cr0,eax")[0], "ok")
        self.assertEqual(isa486.classify("fld st(1)")[0], "ok")

    def test_unusual_reported_as_ambiguous(self):
        r = run(b"\xe4\x60" + RET)              # in al,0x60
        self.assertEqual(r["problems"], [])
        self.assertEqual(r["ambiguous"], [(0, "in", b"\xe4\x60")])


class DataInCode(unittest.TestCase):
    def test_text_after_ret_left_out(self):
        text = b"Copyright (c) arpl outs\x00\x00"   # decodes to arpl, outs, ...
        r = run(RET + text + b"\x90" + RET)
        self.assertEqual(r["problems"], [])
        self.assertEqual(r["ambiguous"], [])
        self.assertEqual([k for _, _, k in r["data"]], ["text"])

    def test_text_cannot_hide_escape(self):
        # text ends at its NULs: an MMX instruction right after it is decoded from its start
        r = run(RET + b"abcdefgh\x00\x0f\xf5\xc1" + RET)
        self.assertEqual([k for _, _, k in r["data"]], ["text"])
        self.assertTrue(any(m == "pmaddwd" for _, _, m, _ in r["problems"]))

    def test_printable_immediate_in_code_is_not_text(self):
        # mov dword [ebp-8],'ABCD' ; mov dword [ebp-4],0 : printable bytes inside code, not
        # after a transfer: decoded as code, nothing left out
        code = b"\xc7\x45\xf8ABCD\xc7\x45\xfcEFGH\xc7\x45\xf4\x00\x00\x00\x00" + RET
        r = run(code)
        self.assertEqual(r["data"], [])
        self.assertEqual(r["problems"], [])

    def test_indexed_jump_table_left_out(self):
        # jmp [eax*4+0x10]; padding; table at 0x10 of three code addresses; code after it
        code = bytearray(b"\xff\x24\x85\x10\x00\x00\x00" + b"\x90" * 9)
        code += (0).to_bytes(4, "little") + (7).to_bytes(4, "little") + (0x1c).to_bytes(4, "little")
        code += b"\x31\xc0" + RET
        r = run(bytes(code))
        self.assertIn((0x10, 0x1c, "jump table"), r["data"])
        self.assertEqual(r["problems"], [])

    def test_unreferenced_dwords_decoded(self):
        # the same dwords without an indexed reference are decoded as code, not left out
        code = RET + (0x0FF50F00).to_bytes(4, "little") + RET
        r = run(code)
        self.assertEqual([d for d in r["data"] if d[2] == "jump table"], [])
        self.assertTrue(r["problems"])


class RuntimeLocations(unittest.TestCase):
    def test_ambiguous_site_requires_exact_location_and_bytes(self):
        reviewed = {("clib3r.lib", "setjmp", "_TEXT", 2, "verr", "0f00e2")}
        for start in (0x1000, 0x3000):
            segments = [(start, start + 16, "clib3r.lib", "setjmp", "_TEXT"),
                        (start + 16, start + 32, "caller.obj", "caller.obj", "_TEXT")]
            verr = bytes.fromhex("0f00e2")
            self.assertIn(isa486.ambiguity_site(start + 2, "verr", verr, segments), reviewed)
            self.assertNotIn(isa486.ambiguity_site(start + 3, "verr", verr, segments), reviewed)
            self.assertNotIn(isa486.ambiguity_site(start + 18, "verr", verr, segments), reviewed)
            self.assertNotIn(isa486.ambiguity_site(start + 2, "verr", bytes.fromhex("0f00e3"),
                                                 segments), reviewed)
            self.assertIsNone(isa486.ambiguity_site(start + 14, "verr", verr, segments))


if __name__ == "__main__":
    unittest.main()
