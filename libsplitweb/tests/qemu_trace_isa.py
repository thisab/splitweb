#!/usr/bin/env python3
"""Classify the guest code QEMU translated in a run (D4, emulated reachability only).

Usage: qemu_trace_isa.py LOG --expect-mmx yes|no

LOG is the output of qemu-i386 -d in_asm -D LOG. When QEMU is built without a disassembler, each
translation block appears as "IN:", its guest address and "OBJD-T:" lines of raw bytes. Every
block starts and ends on an instruction boundary, so the blocks are joined and disassembled in one
objdump pass, and each instruction is classified with client-win32/tests/isa486.py: against the
486/387 list, and as original MMX when it is not on it. A block is translated before it first
runs, so an instruction that never appears in the log never ran in that process; one that appears
may have been translated without running (QEMU translates whole blocks). The result therefore
shows that nothing beyond the expected set was reachable, never that something ran.

Exit status 0 when: with --expect-mmx no, no translated instruction is MMX or beyond 486/387
other than cpuid; with --expect-mmx yes, MMX instructions were translated and emms with them,
and nothing beyond 486/387 + original MMX + cpuid appears. Emulation is never hardware evidence.
"""
import argparse
import bisect
import os
import re
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..",
                                "client-win32", "tests"))
import isa486  # noqa: E402

ADDR = re.compile(r"^0x([0-9a-fA-F]+):")


def blocks(path):
    """{address: bytes} of the translation blocks in LOG (the first copy of each)."""
    out = {}
    cur, buf = None, []
    with open(path, encoding="ascii", errors="replace") as f:
        for ln in f:
            ln = ln.strip()
            m = ADDR.match(ln)
            if m:
                cur, buf = int(m.group(1), 16), []
                continue
            if ln.startswith("OBJD-T:") and cur is not None:
                buf.append(ln.split(":", 1)[1].strip())
                continue
            if ln.startswith("----") or ln.startswith("IN:"):
                if cur is not None and buf and cur not in out:
                    out[cur] = bytes.fromhex("".join(buf))
                cur, buf = None, []
    if cur is not None and buf and cur not in out:
        out[cur] = bytes.fromhex("".join(buf))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("log")
    ap.add_argument("--expect-mmx", choices=("yes", "no"), required=True)
    a = ap.parse_args()
    tbs = blocks(a.log)
    if not tbs:
        print(f"{a.log}: no translation blocks with raw bytes (OBJD-T) found")
        return 2
    addrs = sorted(tbs)
    offs, blob = [], bytearray()
    for ad in addrs:
        offs.append(len(blob))
        blob += tbs[ad]
    with tempfile.NamedTemporaryFile(suffix=".bin", delete=False) as t:
        t.write(blob)
        tmp = t.name
    try:
        lines = isa486.objdump(tmp, binary=True)
    finally:
        os.unlink(tmp)
    n = mmx = emms = cpuid = 0
    beyond, unknown, mmx_mn = {}, {}, set()
    mmx_blocks = set()
    for off, _, text in lines:
        k = bisect.bisect_right(offs, off) - 1
        ga = addrs[k] + off - offs[k]
        n += 1
        kind, mn = isa486.classify(text)
        if kind == "ok":
            continue
        if kind == "unknown":
            unknown.setdefault(mn, ga)
            continue
        if mn == "cpuid":
            cpuid += 1
            continue
        kind2, mn2 = isa486.classify(text, "mmx")
        if kind2 == "ok":
            mmx += 1
            mmx_mn.add(mn2)
            mmx_blocks.add(addrs[k])
            if mn2 == "emms":
                emms += 1
            continue
        beyond.setdefault(mn, ga)
    print(f"{a.log}: {len(tbs)} translation blocks, {n} instructions; {mmx} original MMX "
          f"({emms} emms) in {len(mmx_blocks)} blocks, {len(mmx_mn)} distinct; {cpuid} cpuid")
    for mn, ga in sorted(beyond.items()):
        print(f"  beyond 486/387 + MMX: {mn} first at {ga:#x}")
    for mn, ga in sorted(unknown.items()):
        print(f"  undecoded: {mn} first at {ga:#x}")
    ok = not beyond and not unknown
    if a.expect_mmx == "no":
        ok = ok and mmx == 0
    else:
        ok = ok and mmx > 0 and emms > 0
    print(f"RESULT: {'ok' if ok else 'FAILED'} (expect MMX {a.expect_mmx})")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
