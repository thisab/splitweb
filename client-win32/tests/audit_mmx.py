"""Instruction audit of assembled MMX objects (D4), before they are linked.

Usage: python3 audit_mmx.py OBJ...   (COFF objects from NASM -fwin32)

For each object, every instruction of its code sections is decoded by objdump and checked
against the "mmx" region rules of isa486.py: the 486 integer set and the original MMX set only
(no x87, no MMX extension, SSE, SSE2, 3DNow! or later instruction; MM0-MM7 operands only), no
CPUID, single-byte NOP padding only, and EMMS before every RET reached after MMX code (linear
scan from each global function). Prints the mnemonic counts and exits 1 on any problem.
"""
import re
import subprocess
import sys

import isa486


def code_sections(path):
    """Numbers (as objdump -t gives them, from 1) of the object's CODE sections."""
    r = subprocess.run(["objdump", "-h", path], capture_output=True, text=True,
                       env={"LC_ALL": "C"}, check=True)
    lines = r.stdout.splitlines()
    out = set()
    for i, ln in enumerate(lines):
        m = re.match(r"\s*(\d+)\s+\S+\s+[0-9a-f]{8}\s", ln)
        if m and i + 1 < len(lines) and "CODE" in lines[i + 1]:
            out.add(int(m.group(1)) + 1)
    return out


def functions(path):
    """Global symbols of the object's code sections (the constant tables in .rdata are not
    functions, and their offsets must not reset the EMMS scan)."""
    code = code_sections(path)
    r = subprocess.run(["objdump", "-t", path], capture_output=True, text=True,
                       env={"LC_ALL": "C"}, check=True)
    out = []
    for ln in r.stdout.splitlines():
        m = re.match(r"\[\s*\d+\]\(sec\s+(\d+)\).*\(scl\s+2\)\s+\(nx 0\)\s+0x([0-9a-f]+)\s+(\S+)$", ln)
        if m and int(m.group(1)) in code:
            out.append((int(m.group(2), 16), m.group(3)))
    return out


def audit(path):
    lines = isa486.objdump(path)
    problems = []
    counts = {}
    for addr, raw, text in lines:
        kind, mn = isa486.classify(text, "mmx")
        if kind != "ok":
            problems.append(f"{addr:#06x} {kind}: {text}")
        else:
            counts[mn] = counts.get(mn, 0) + 1
    starts = [a for a, _ in functions(path)]
    if not starts:
        problems.append("no global function symbols")
    for addr, text in isa486.emms_problems(lines, starts):
        problems.append(f"{addr:#06x} RET after MMX without EMMS: {text}")
    return counts, problems, len(starts)


def main(paths):
    ok = True
    total = {}
    for p in paths:
        counts, problems, nfun = audit(p)
        n = sum(counts.values())
        mmx = sum(v for k, v in counts.items() if k in isa486.MMX)
        print(f"{p}: {n} instructions ({mmx} MMX) in {nfun} functions"
              + ("" if not problems else f"; {len(problems)} PROBLEMS"))
        for q in problems[:20]:
            print("  FAIL", q)
        ok = ok and not problems
        for k, v in counts.items():
            total[k] = total.get(k, 0) + v
    print("mnemonics:", " ".join(f"{k}:{total[k]}" for k in sorted(total)))
    print("MMX mnemonics used:", " ".join(sorted(k for k in total if k in isa486.MMX)))
    print("RESULT:", "ok" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
