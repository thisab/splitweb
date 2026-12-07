"""Static checks of the benchmark executables (MASKBENCH.EXE and the others) with the helpers of the client's checker
(client-win32/tests/check_exe.py): every import on the Windows 95 list, and nothing
beyond the 486 integer and 387 floating-point instruction sets (D-064). The client's
checks of its run-time loaded Winsock and common-dialog functions do not apply.

Functions this benchmark adds to the list, each checked as present in the original
Windows 95:
- GDI32: CreateBitmap, CreateDIBSection (introduced with Windows 95 and NT 3.5),
  CreateSolidBrush, PatBlt;
- KERNEL32 (from the C runtime's console support): ReadConsoleInputA, SetConsoleMode,
  part of the Windows 95 console API; GetSystemInfo (SYSINFO.EXE), core Win32 since
  Windows NT 3.1 and Windows 95; GetFileSize, GetProcessHeap (MASKB24.EXE), core
  Win32 since Windows NT 3.1 and Windows 95.
- GDI32 (MASKDEP.EXE): GetBitmapBits, GetNearestColor, GetPaletteEntries, SelectPalette,
  RealizePalette, from the Windows 3.x GDI and kept in Win32; CreateHalftonePalette,
  introduced with Windows 95 and NT 3.5.
- GDI32 (MASKPAL.EXE): CreatePalette, GetNearestPaletteIndex, GetSystemPaletteEntries,
  palette functions of the Windows 3.0 GDI kept in Win32.
- USER32: PeekMessageA (MASKB24.EXE), core Win32 since Windows NT 3.1 and Windows 95;
  GetForegroundWindow, SetForegroundWindow (MASKPAL.EXE), likewise.
GdiFlush is not imported: it is looked up at run time and skipped if absent.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "client-win32", "tests"))
import check_exe as c  # noqa: E402

c.WIN95["GDI32.DLL"] |= {"CreateBitmap", "CreateDIBSection", "CreateSolidBrush", "PatBlt",
                         "GetBitmapBits", "GetNearestColor", "GetPaletteEntries", "SelectPalette",
                         "RealizePalette", "CreateHalftonePalette", "CreatePalette",
                         "GetNearestPaletteIndex", "GetSystemPaletteEntries"}
c.WIN95["KERNEL32.DLL"] |= {"ReadConsoleInputA", "SetConsoleMode", "GetSystemInfo",
                            "GetFileSize", "GetProcessHeap"}
c.WIN95["USER32.DLL"] |= {"PeekMessageA", "GetForegroundWindow", "SetForegroundWindow"}


def main():
    path = sys.argv[1]
    ok = True
    for dll, funcs in sorted(c.imports(path).items()):
        stubs = [f for f in funcs if f in c.RUNTIME_STUBS_9X.get(dll, set())]
        bad = [f for f in funcs if f not in c.WIN95.get(dll, set()) and f not in stubs]
        if dll not in c.ALLOWED_DLLS or bad:
            ok = False
        print(f"{dll}: {len(funcs)} functions" + (f"; NOT on the Windows 95 list: {' '.join(bad)}" if bad else "")
              + (f"; runtime imports not implemented on 9x (not called): {' '.join(stubs)}" if stubs else "")
              + ("" if dll in c.ALLOWED_DLLS else "; DLL not allowed"))
    lines = c.disassemble(path)
    tables = c.jump_tables(lines)
    if tables:
        lines = []
        pieces = [(None, tables[0][0])] + [(tables[i][1], tables[i + 1][0] if i + 1 < len(tables) else None)
                                           for i in range(len(tables))]
        for start, stop in pieces:
            if start is None or stop is None or start < stop:
                lines += c.disassemble(path, start, stop)
    found = {}
    for _, _, m in lines:
        if m and c.FORBIDDEN.match(m) and m not in c.NOT_FORBIDDEN:
            found[m] = found.get(m, 0) + 1
    print("instructions: " + (f"FAIL, beyond the 486/387: {found}" if found else "nothing beyond the 486 and 387 sets")
          + (f" ({len(tables)} switch jump tables left out)" if tables else ""))
    ok &= not found
    print("RESULT:", "ok" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
