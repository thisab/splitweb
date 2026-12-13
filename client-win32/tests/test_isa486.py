"""Tests of the 486/387 instruction allow-list (tests/isa486.py), on raw byte sequences decoded
by objdump as 32-bit code. Run from client-win32: python3 tests/test_isa486.py"""
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import isa486  # noqa: E402

RET = b"\xc3"


def run(code, extra_ranges=None, regions=None, relocs=None, base=0, boundaries=()):
    with tempfile.NamedTemporaryFile(suffix=".bin", delete=False) as f:
        f.write(code)
        path = f.name
    try:
        ranges = extra_ranges or [(base, base + len(code))]
        return isa486.check(path, ranges, lambda a, n: code[max(a - base, 0):a - base + n] if a >= base else b"",
                            binary=True, regions=regions, relocs=relocs, vma=base, boundaries=boundaries)
    finally:
        os.unlink(path)


def problems(code, regions=None):
    return [(k, m) for _, k, m, _ in run(code, regions=regions)["problems"]]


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
    "nop dword [eax] (P6 multi-byte NOP)": b"\x0f\x1f\x00",
}

# original MMX: allowed only inside an "mmx" region
ORIGINAL_MMX = {
    "emms": b"\x0f\x77",
    "movd mm0,eax; movq mm1,[esi]": b"\x0f\x6e\xc0\x0f\x6f\x0e",
    "pmaddwd, pmulhw, pmullw": b"\x0f\xf5\xc1\x0f\xe5\xc1\x0f\xd5\xc1",
    "packuswb, punpcklbw, psraw imm": b"\x0f\x67\xc1\x0f\x60\xc1\x0f\x71\xe0\x02",
    "paddusb, psubsw, pcmpgtd, pandn, pxor": b"\x0f\xdc\xc1\x0f\xe9\xc1\x0f\x66\xc1\x0f\xdf\xc1\x0f\xef\xc1",
}

# beyond original MMX: never allowed, not even inside an "mmx" region
NOT_ORIGINAL_MMX = {
    "pshufw (SSE integer)": b"\x0f\x70\xc1\x00",
    "pmulhuw (SSE integer)": b"\x0f\xe4\xc1",
    "pavgb (SSE integer)": b"\x0f\xe0\xc1",
    "pmovmskb (SSE integer)": b"\x0f\xd7\xc1",
    "psadbw (SSE integer)": b"\x0f\xf6\xc1",
    "pminub (SSE integer)": b"\x0f\xda\xc1",
    "movntq (SSE integer)": b"\x0f\xe7\x01",
    "paddq mm (SSE2)": b"\x0f\xd4\xc1",
    "movq xmm0,xmm1 (SSE2)": b"\xf3\x0f\x7e\xc1",
    "paddw xmm (SSE2)": b"\x66\x0f\xfd\xc1",
    "pfadd (3DNow!)": b"\x0f\x0f\xc1\x9e",
    "femms (3DNow!)": b"\x0f\x0e",
    "prefetch (3DNow!)": b"\x0f\x0d\x00",
    "fld1 (x87 inside MMX code)": b"\xd9\xe8",
    "cpuid": b"\x0f\xa2",
    "cmove (P6)": b"\x0f\x44\xc1",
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


class DispatchedRegions(unittest.TestCase):
    def test_original_mmx_only_in_mmx_region(self):
        for name, code in ORIGINAL_MMX.items():
            with self.subTest(name):
                full = code + RET
                self.assertEqual(problems(full, [(0, len(full), "mmx")]), [])
                self.assertTrue(problems(full))                          # outside: fails
                self.assertTrue(problems(full, [(0, len(full), "cpuid")]))

    def test_beyond_original_mmx_fails_in_mmx_region(self):
        for name, code in NOT_ORIGINAL_MMX.items():
            with self.subTest(name):
                full = code + RET
                p = problems(full, [(0, len(full), "mmx")])
                self.assertTrue(p, f"{name} passed in an MMX region")

    def test_region_bounds(self):
        # two pmaddwd: the first inside the region, the second just after it
        code = b"\x0f\xf5\xc1" + b"\x0f\xf5\xc1" + RET
        r = run(code, regions=[(0, 3, "mmx")])
        self.assertEqual([a for a, _, _, _ in r["problems"]], [3])

    def test_cpuid_only_in_cpuid_region(self):
        code = b"\x31\xc0\x0f\xa2" + RET                  # xor eax,eax; cpuid
        self.assertEqual(problems(code, [(0, len(code), "cpuid")]), [])
        self.assertTrue(problems(code))
        self.assertTrue(problems(code, [(0, len(code), "mmx")]))
        # the CPU-detection region allows nothing else beyond the 486/387
        self.assertTrue(problems(b"\x0f\x6e\xc0" + RET, [(0, 4, "cpuid")]))

    def test_mmx_operands(self):
        self.assertEqual(isa486.classify("movq mm0,QWORD PTR [esi]", "mmx")[0], "ok")
        self.assertEqual(isa486.classify("movq xmm0,QWORD PTR [esi]", "mmx")[0], "beyond")
        self.assertEqual(isa486.classify("movd mm0,eax")[0], "beyond")
        self.assertEqual(isa486.classify("nop")[0], "ok")
        self.assertEqual(isa486.classify("nop DWORD PTR [eax]")[0], "beyond")

    def test_emms_before_ret(self):
        good = b"\x0f\xf5\xc1\x0f\x77\x5b" + RET          # pmaddwd; emms; pop; ret
        bad = b"\x0f\xf5\xc1\x5b" + RET                     # pmaddwd; pop; ret
        late = b"\x0f\x77" + RET + b"\x0f\xf5\xc1" + RET     # second function lacks EMMS
        for code, starts, n in ((good, [0], 0), (bad, [0], 1), (late, [0], 1), (late, [0, 3], 1)):
            lines = run(code, regions=[(0, len(code), "mmx")])["lines"]
            self.assertEqual(len(isa486.emms_problems(lines, starts)), n, code.hex())
        # a new function start clears the state: here the second function has no MMX
        code = b"\x0f\xf5\xc1\x0f\x77" + RET + b"\x31\xc0" + RET
        lines = run(code, regions=[(0, len(code), "mmx")])["lines"]
        self.assertEqual(isa486.emms_problems(lines, [0, 6]), [])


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


# The bytes 0x464541-0x464590 of an experimental client build (D7 E2): the end of mc_guard_allow_
# (inc; jmp rel32), the five-entry jump table of the next function placed BEFORE it at 0x46454c,
# and mc_state_name_ (cmp eax,4; ja; jmp [eax*4+0x46454c]; five "mov eax, string; ret" cases and the
# default). In a linear sweep the table's last entry swallows "83 f8" and "ff 24 85 4c" becomes the
# immediate of "and eax", so the first decoding never shows the indexing jump; the table's first
# dword decodes as "ins" (0x6c). The relocation sites are those of the build: the five entries, the
# jump's disp32 and the six string immediates.
STATE_NAME_BASE = 0x464541
STATE_NAME = bytes.fromhex(
    "ff869c000000e9d9fbffff6c45460072454600784546007e4546008445460083f8047725ff24854c454600"
    "b80c914700c3b813914700c3b81d914700c3b828914700c3b831914700c3b83d914700c3")
STATE_NAME_TABLE = (0x46454c, 0x464560)
STATE_NAME_RELOCS = {0x46454c, 0x464550, 0x464554, 0x464558, 0x46455c, 0x464568, 0x46456d,
                     0x464573, 0x464579, 0x46457f, 0x464585, 0x46458b}


class TableBeforeItsJump(unittest.TestCase):
    def test_first_decoding_misses_the_jump(self):
        # the defect this guards against: without relocations (the former rule) the table is not
        # found and its first dword is decoded as "ins"
        r = run(STATE_NAME, base=STATE_NAME_BASE)
        self.assertEqual([d for d in r["data"] if "jump" in d[2]], [])
        self.assertIn((0x46454c, "ins"), [(a, m) for a, m, _ in r["ambiguous"]])

    def test_found_in_the_bytes_and_confirmed(self):
        r = run(STATE_NAME, base=STATE_NAME_BASE, relocs=STATE_NAME_RELOCS)
        self.assertIn(STATE_NAME_TABLE + ("jump table",), r["data"])
        self.assertEqual(r["tables"], {0x46454c: 0x464560})
        self.assertEqual(r["problems"], [])
        self.assertEqual(r["ambiguous"], [])
        # the function after the table is decoded from its first byte
        self.assertIn((0x464565, "jmp    DWORD PTR [eax*4+0x46454c]"),
                      [(a, t) for a, _, t in r["lines"]])

    def test_entries_without_relocations_are_not_left_out(self):
        # the same bytes, but the table's dwords are not relocation sites: nothing is left out,
        # the "ins" is reported, and so is the relocated indexing site whose table is unconfirmed
        relocs = STATE_NAME_RELOCS - {0x46454c, 0x464550, 0x464554, 0x464558, 0x46455c}
        r = run(STATE_NAME, base=STATE_NAME_BASE, relocs=relocs)
        self.assertEqual(r["tables"], {})
        self.assertIn((0x46454c, "ins"), [(a, m) for a, m, _ in r["ambiguous"]])
        self.assertIn((0x464565, "unconfirmed jump table"), [(a, m) for a, _, m, _ in r["problems"]])

    def test_run_stops_at_the_last_relocated_entry(self):
        # a later instruction placed right after the table ("cpuid; nop" in place of the 3-byte
        # "cmp eax,4") is still decoded and reported: the code after the table is not a relocation
        # site, so the run cannot absorb it
        code = bytearray(STATE_NAME)
        i = 0x464560 - STATE_NAME_BASE
        code[i:i + 3] = b"\x0f\xa2\x90"
        r = run(bytes(code), base=STATE_NAME_BASE, relocs=STATE_NAME_RELOCS)
        self.assertEqual(r["tables"], {0x46454c: 0x464560})
        self.assertIn((0x464560, "beyond", "cpuid"), [(a, k, m) for a, k, m, _ in r["problems"]])

    def test_unconfirmable_table_is_decoded_and_reported(self):
        # with a 2-byte "cpuid" in place of the 3-byte "cmp", the final decoding swallows the
        # indexing jump again: the table is not confirmed and is decoded as code ("ins" reported).
        # The linear sweep then also swallows the cpuid itself (the last entry's "00 84 45 46 00"
        # takes "0f a2" as its displacement), which is why the unconfirmed relocated site must be
        # a failure of its own: it is what makes this case fail.
        code = bytearray(STATE_NAME)
        i = 0x464560 - STATE_NAME_BASE
        code[i:i + 2] = b"\x0f\xa2"
        r = run(bytes(code), base=STATE_NAME_BASE, relocs=STATE_NAME_RELOCS)
        self.assertEqual(r["tables"], {})
        found = [(a, m) for a, _, m, _ in r["problems"]]
        self.assertIn((0x464565, "unconfirmed jump table"), found)
        self.assertNotIn((0x464560, "cpuid"), found)       # hidden by the sweep, as stated
        self.assertIn((0x46454c, "ins"), [(a, m) for a, m, _ in r["ambiguous"]])

    def test_pattern_inside_an_instruction_does_not_hide_data(self):
        # "add eax, 0x8524ff00" carries the bytes ff 24 85; the next four bytes (a relocation site
        # in this test) name 0x20, where four dwords that point into the code and are relocation
        # sites start, the first decoding as "ins". No decoded instruction indexes 0x20, so the
        # candidate is not confirmed: the dwords are decoded and checked, and the site is reported.
        code = bytearray(b"\x05\x00\xff\x24\x85" + (0x20).to_bytes(4, "little") + RET)
        code += b"\x90" * (0x20 - len(code))
        code += (0x6c).to_bytes(4, "little") + (0x08).to_bytes(4, "little") * 3
        code += b"\x90" * (0x70 - len(code)) + RET
        relocs = {5, 0x20, 0x24, 0x28, 0x2c}
        r = run(bytes(code), relocs=relocs)
        self.assertEqual(r["tables"], {})
        self.assertEqual(r["unconfirmed"], [0x20])
        self.assertIn((0x20, "ins"), [(a, m) for a, m, _ in r["ambiguous"]])
        self.assertIn((2, "unconfirmed jump table"), [(a, m) for a, _, m, _ in r["problems"]])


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


# The end of one module and the start of the next (the OpenWatcom startup module cstrtwwt): RET,
# an alignment byte, then "jmp rel32", a version dword and the runtime's banner text. The 0x00
# decodes as "add cl, ch" and swallows the E9, so without the module boundary the sweep's
# resynchronisation, and the ambiguous site it reports in the text, depends on the jump's
# displacement, which changes with the layout.
def wstart(rel32):
    return b"\x59\x5b\xc3\x00\xe9" + rel32 + b"\x03\x10\x40\x00Open Watcom\x00"


class ModuleBoundaries(unittest.TestCase):
    def outs_offsets(self, rel32, boundaries):
        r = run(wstart(rel32), boundaries=boundaries)
        return [a - 4 for a, m, _ in r["ambiguous"] if m == "outs"]

    def test_without_boundaries_the_site_depends_on_the_layout(self):
        self.assertNotEqual(self.outs_offsets(b"\x61\x09\x00\x00", ()),
                            self.outs_offsets(b"\x11\x0a\x00\x00", ()))

    def test_restart_at_the_module_gives_the_same_sites_for_every_layout(self):
        sites = []
        for rel32 in (b"\x61\x09\x00\x00", b"\x11\x0a\x00\x00"):
            r = run(wstart(rel32), boundaries={4})
            self.assertIn((4, "jmp"), [(a, t.split()[0]) for a, _, t in r["lines"]])
            sites.append(self.outs_offsets(rel32, {4}))
        self.assertEqual(sites[0], sites[1])
        self.assertEqual(sites[0][0], 0x0B)     # the reviewed cstrtwwt site

    def test_restart_exposes_an_instruction_the_sweep_hid(self):
        # "00 0f" is "add [edi], cl" and "a2 imm32" a store: the CPUID at the module start is
        # swallowed by the alignment byte unless decoding restarts there
        code = b"\xc3\x00\x0f\xa2" + b"\x90" * 6 + b"\xc3"
        self.assertEqual(run(code)["problems"], [])
        self.assertIn(("beyond", "cpuid"), [(k, m) for _, k, m, _ in run(code, boundaries={2})["problems"]])

    def test_boundaries_do_not_change_the_data_rules(self):
        # text right at a boundary, after an instruction that falls through into it, is still
        # decoded: a module start is not a place where execution cannot fall
        code = b"\xb8\x01\x00\x00\x00" + b"lmnop!\x00\x00" + b"\xc3"     # 6c: insb
        self.assertEqual([d for d in run(code)["data"] if d[2] == "text"], [])
        self.assertEqual([d for d in run(code, boundaries={5})["data"] if d[2] == "text"], [])
        self.assertIn("ins", [m for _, m, _ in run(code, boundaries={5})["ambiguous"]])


if __name__ == "__main__":
    unittest.main()
