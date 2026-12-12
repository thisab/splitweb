#!/usr/bin/env python3
"""Checks a small diagnostic executable (diag/memdiag.c): Windows 95 imports only, and
every instruction of its code segments on the 486/387 allow-list (same lists and decoder
as check_exe.py). Usage: check_diag.py EXE MAP"""
import sys

import check_exe
import isa486


# Functions the diagnostic needs beyond the client's own list, all present on the original
# Windows 95 (Win32 API since Windows 95/NT 3.1; the registry functions are the ones
# KB174631 uses for the Windows 95 performance registry; d3_pair.c ran the process
# functions on Windows 98).
DIAG_WIN95 = {
    "ADVAPI32.DLL": {"RegCloseKey", "RegEnumKeyA", "RegOpenKeyExA", "RegQueryValueExA"},
    "KERNEL32.DLL": {"CreateProcessA", "GetExitCodeProcess", "Sleep", "WaitForSingleObject"},
}


def main():
    path, map_path = sys.argv[1], sys.argv[2]
    ok = True
    for dll, funcs in sorted(check_exe.imports(path).items()):
        stubs = [f for f in funcs if f in check_exe.RUNTIME_STUBS_9X.get(dll, set())]
        bad = [f for f in funcs if f not in check_exe.WIN95.get(dll, set()) and f not in stubs
               and f not in DIAG_WIN95.get(dll, set())]
        if (dll not in check_exe.ALLOWED_DLLS and dll not in DIAG_WIN95) or bad:
            ok = False
        print(f"{dll}: {len(funcs)} functions" + (f"; not on the Windows 95 list: {' '.join(bad)}" if bad else ""))
    ranges, syms, _ = isa486.map_code(map_path)
    r = isa486.check(path, ranges, check_exe.pe_image(path))
    n = sum(r["counts"].values())
    if not n:
        ok = False
    if r["problems"]:
        ok = False
        for addr, kind, mn, text in r["problems"][:40]:
            print(f"  {addr:#010x} {kind:8} {text}    [{isa486.symbol_at(syms, addr)}]")
    print(f"instructions: {n} decoded, {len(r['problems'])} outside the 486/387 allow-list")
    print("RESULT:", "ok" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
