"""Static checks of the Win32 client executable (milestone 2.5c).

Usage: python3 check_exe.py SPLITWEB.EXE

1. Imports: every DLL is one of a clean Windows 95 installation's that this phase
   allows, and every imported function is on the list below of functions present in
   the original Windows 95. The list is this project's record of what was checked,
   not a general reference: a new import fails the check until it is reviewed and added.
2. Instructions: objdump's disassembly contains nothing beyond the 486 integer set and
   the 387 floating-point set (D-064). OpenWatcom merges code and data into one
   section, so data is disassembled too; a match there is a false alarm to examine,
   never a pass. One kind of data is recognised: a switch's jump table, the target of
   an indexed "jmp *TABLE(,%reg,4)" whose dwords all point into the code. Tables are
   left out and the code between them is disassembled again in separate pieces, so
   that the instructions after a table are decoded from their real start.

3. Notices (D-018): the executable contains the Open Watcom runtime's own copyright
   string and Splitweb's OWPL source-availability notice with the pinned source URL,
   each as one contiguous string.

Exit status 0 if every check passes, 1 otherwise.
"""
import re
import struct
import subprocess
import sys

NOTICES = {
    "runtime copyright": b"Open Watcom C/C++32 Run-Time system. Copyright (c) Open Watcom "
                         b"Contributors 2002-2026. Portions Copyright (C) Sybase, Inc. 1988-2002.",
    "OWPL notice": b"they remain under the Sybase Open Watcom Public License version 1.0",
    "pinned source URL": b"https://github.com/open-watcom/open-watcom-v2/tree/"
                         b"863c45c6e5a507a5466c38fbbb7cf1171b23c5f8",
    # the image codecs linked since C2f (src/main.c, Help, About)
    "IJG acknowledgement": b"This software is based in part on the work of the Independent JPEG Group.",
    "zlib notice": b"zlib 1.3.2 (inflate): Copyright (C) 1995-2026 Jean-loup Gailly and Mark Adler",
}

ALLOWED_DLLS = {"KERNEL32.DLL", "USER32.DLL", "GDI32.DLL"}

# Functions checked as present in the original Windows 95 (Win32 API as shipped in
# 1995). Grouped by DLL; keep sorted.
WIN95 = {
    "KERNEL32.DLL": """
        CloseHandle CreateEventA CreateFileA DeleteFileA ExitProcess FlushFileBuffers FreeEnvironmentStringsA
        GetACP GetCPInfo GetCommandLineA GetConsoleMode GetCurrentDirectoryA GetCurrentProcess
        GetCurrentThreadId GetEnvironmentStrings GetEnvironmentStringsA GetFileType
        GetFileAttributesA GetFullPathNameA GetLastError GetModuleFileNameA GetModuleHandleA GetOEMCP
        FreeLibrary GetPrivateProfileIntA GetPrivateProfileSectionA GetPrivateProfileStringA GetProcAddress GetStartupInfoA
        GetStdHandle GetTickCount GetVersion GetVersionExA GlobalMemoryStatus HeapAlloc
        HeapCreate HeapDestroy HeapFree HeapReAlloc HeapSize HeapValidate LoadLibraryA
        LocalAlloc LocalFree MoveFileA MulDiv MultiByteToWideChar QueryPerformanceCounter
        QueryPerformanceFrequency ReadFile RtlUnwind SetConsoleCtrlHandler SetEnvironmentVariableA
        SetFilePointer SetHandleCount SetLastError SetStdHandle SetUnhandledExceptionFilter
        UnhandledExceptionFilter VirtualAlloc VirtualFree VirtualQuery WideCharToMultiByte
        WriteConsoleA WriteFile WritePrivateProfileStringA lstrcatA lstrcpynA lstrcmpA lstrcmpiA lstrcpyA lstrlenA
    """,
    "USER32.DLL": """
        AppendMenuA BeginPaint CallWindowProcA CharUpperA ClientToScreen CreateAcceleratorTableA CreateMenu
        CreatePopupMenu CreateWindowExA CreateCursor DestroyCursor GetCursor GetCursorPos SetCursor
        ScreenToClient WindowFromPoint
        CreateDialogIndirectParamA DefWindowProcA DestroyAcceleratorTable DestroyWindow DialogBoxIndirectParamA DispatchMessageA EnableWindow
        EndDialog GetDlgItemTextA MessageBeep SendDlgItemMessageA SetDlgItemTextA
        EndPaint GetClientRect GetDC GetDlgItem GetForegroundWindow GetLastActivePopup GetMessageA GetQueueStatus GetUpdateRect GetUpdateRgn GetScrollInfo
        GetSysColor GetSystemMetrics SetRect SystemParametersInfoA GetWindowRect GetFocus GetWindowTextA GetWindowTextLengthA IntersectRect InvalidateRect IsDialogMessageA IsIconic IsWindowEnabled IsWindowVisible KillTimer
        LoadCursorA LoadIconA MessageBoxA MoveWindow PostMessageA PostQuitMessage
        RegisterClassA ReleaseDC ScrollDC ScrollWindowEx SendMessageA SetFocus SetCursorPos SetScrollInfo SetTimer
        SetForegroundWindow SetWindowLongA SetWindowPos SetWindowTextA ShowWindow TranslateAcceleratorA
        TranslateMessage UpdateWindow wvsprintfA wsprintfA
    """,
    "GDI32.DLL": """
        BitBlt CreateCompatibleBitmap CreateCompatibleDC CreateDIBSection CreateFontA CreatePalette
        CreateRectRgn CreateSolidBrush DeleteDC
        DeleteObject EnumFontFamiliesA ExtTextOutA GetBitmapBits GetDIBits GetDeviceCaps GetPaletteEntries
        GetPixel GetRegionData GetStockObject GetSystemPaletteEntries
        GetTextExtentPoint32A GetTextMetricsA RealizePalette SelectClipRgn SelectObject SelectPalette
        UnrealizeObject
        SetBkColor SetBkMode
        SetDIBitsToDevice SetPixel SetRectRgn SetStretchBltMode SetTextAlign SetTextColor
        SetViewportOrgEx StretchDIBits
    """,
}
WIN95 = {k: set(v.split()) for k, v in WIN95.items()}

# Not imported: network mode loads WSOCK32.DLL with LoadLibraryA and resolves these
# Windows Sockets 1.1 functions with GetProcAddress (src/net.c, D-086), so that the
# program starts without TCP/IP. All are in the Windows Sockets 1.1 specification and
# implemented by the WSOCK32.DLL of Windows 95 and 98; the strings must match.
WSOCK32_DYNAMIC = set("""
    WSAAsyncGetHostByName WSAAsyncSelect WSACancelAsyncRequest WSACleanup WSAGetLastError
    WSAStartup closesocket connect htons inet_addr recv send setsockopt socket
""".split())

# Not imported either: the Save dialog of downloads (src/dl.c) loads COMDLG32.DLL when
# first needed and resolves GetSaveFileNameA, present in the COMDLG32.DLL of Windows 95
# (OPENFILENAME given with its Windows 95 size).
COMDLG32_DYNAMIC = {"GetSaveFileNameA"}

# GetSysColor (the decoding note on the status strip, src/draw.c) was already in the
# 16-bit USER of Windows 3.x and is in the Windows 95 USER32.

# Palette functions (src/pal.c, D-108). CreatePalette, GetPaletteEntries,
# GetSystemPaletteEntries, RealizePalette, SelectPalette, UnrealizeObject and GetBitmapBits were already
# in the 16-bit GDI of Windows 3.x and are in the Win32 GDI of Windows 95;
# SetForegroundWindow (test mode only) is in the Windows 95 USER32.
# CreateHalftonePalette is not imported: it is resolved in GDI32.DLL with
# GetProcAddress, and the stand-in layout is used where it is missing (Windows 95:
# not verified on hardware).
#
# Coverage masks (src/mask.c, D-117): CreateDIBSection (the band in the display's
# format) is in the Win32 GDI of Windows 95; CreateSolidBrush was already in the GDI
# of Windows 3.x. GdiFlush, before the client reads or writes the band's pixels,
# is resolved with GetProcAddress as in the 3.4a mask study (its absence only
# skips the flush).
GDI32_DYNAMIC = {"CreateHalftonePalette", "GdiFlush"}

# Exported by Windows 9x KERNEL32 but not implemented there (they fail). Imported by
# the OpenWatcom C runtime, not called by this program; the same runtime, with the same
# imports, ran on Windows 98 SE in sw_test.exe (milestones 2.5a and 2.5b). Reported,
# not failed. Windows 95: not verified on hardware.
RUNTIME_STUBS_9X = {"KERNEL32.DLL": {"GetCommandLineW", "GetModuleFileNameW"}}

# Beyond the 486 and 387: Pentium and later integer and x87 additions, MMX, SSE.
# SSE's packed and scalar suffixes (ps, pd, ss, sd) are not matched on mnemonics starting
# with "f": those are x87 forms with an AT&T size suffix (fcomps, ficomps), part of the
# 387 set; the x87 additions beyond it are listed by name.
FORBIDDEN = re.compile(
    r"^(cpuid|rdtsc|rdmsr|wrmsr|rdpmc|cmpxchg8b|cmov\w+|fcmov\w+|fcomip?|fucomip?|fisttp\w*|"
    r"sysenter|sysexit|syscall|sysret|ud2|emms|femms|movd|movq|pmov\w*|padd\w*|psub\w*|"
    r"pmul\w*|pand\w*|por|pxor|punpck\w*|pack\w*|pcmp\w*|psll\w*|psrl\w*|psra\w*|"
    r"(?!f)\w+ps|(?!f)\w+pd|(?!f)\w+ss|(?!f)\w+sd|ldmxcsr|stmxcsr|fxsave|fxrstor|prefetch\w*|lfence|sfence|"
    r"mfence|clflush|pause|popcnt|lzcnt|tzcnt|movbe|crc32)$")
# names that the pattern above would catch but are 486 instructions
NOT_FORBIDDEN = {"cmpsd", "movsd", "insd", "outsd", "lodsd", "stosd", "scasd", "cmps", "movs",
                 "lods", "stos", "scas", "ins", "outs", "addr16", "data16", "les", "lds", "lss",
                 "lfs", "lgs", "bts", "btr", "btc", "bt", "bsf", "bsr", "jps", "jnps", "rep",
                 "repz", "repnz", "fs", "gs", "ds", "es", "ss", "cs"}


def imports(path):
    data = open(path, "rb").read()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        raise SystemExit("not a PE file")
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    opt = pe + 24
    optsize = struct.unpack_from("<H", data, pe + 20)[0]
    imp_rva = struct.unpack_from("<I", data, opt + 104)[0]
    secs = []
    for i in range(nsec):
        s = opt + optsize + 40 * i
        va, raw_size, raw = struct.unpack_from("<III", data, s + 12)
        vsize = struct.unpack_from("<I", data, s + 8)[0]
        secs.append((va, max(vsize, raw_size), raw))

    def off(rva):
        for va, size, raw in secs:
            if va <= rva < va + size:
                return raw + rva - va
        raise SystemExit(f"rva {rva:#x} outside the sections")

    def cstr(o):
        return data[o:data.index(b"\0", o)].decode("ascii")

    out = {}
    d = off(imp_rva)
    while True:
        ilt, _, _, name, iat = struct.unpack_from("<IIIII", data, d)
        if name == 0:
            break
        dll = cstr(off(name)).upper()
        funcs = []
        t = off(ilt or iat)
        while True:
            e = struct.unpack_from("<I", data, t)[0]
            if e == 0:
                break
            funcs.append(f"#{e & 0xFFFF}" if e & 0x80000000 else cstr(off(e) + 2))
            t += 4
        out[dll] = funcs
        d += 20
    return out


def main():
    path = sys.argv[1]
    ok = True
    for dll, funcs in sorted(imports(path).items()):
        if dll not in ALLOWED_DLLS:
            print(f"FAIL: {dll} is not an allowed DLL")
            ok = False
        stubs = [f for f in funcs if f in RUNTIME_STUBS_9X.get(dll, set())]
        bad = [f for f in funcs if f not in WIN95.get(dll, set()) and f not in stubs]
        print(f"{dll}: {len(funcs)} functions" + (f"; not on the Windows 95 list: {' '.join(bad)}" if bad else "")
              + (f"; runtime imports not implemented on 9x (not called): {' '.join(stubs)}" if stubs else ""))
        if bad:
            ok = False
    data = open(path, "rb").read()
    missing = [f for f in sorted(WSOCK32_DYNAMIC) if b"\0" + f.encode() + b"\0" not in data]
    if b"WSOCK32.DLL\0" not in data or missing:
        print("FAIL: the dynamically loaded Winsock functions differ from the list:", missing)
        ok = False
    else:
        print(f"WSOCK32.DLL (loaded at run time): {len(WSOCK32_DYNAMIC)} functions, all on the Windows Sockets 1.1 list")
    missing = [f for f in sorted(COMDLG32_DYNAMIC) if b"\0" + f.encode() + b"\0" not in data]
    if b"COMDLG32.DLL\0" not in data or missing:
        print("FAIL: the dynamically loaded common-dialog functions differ from the list:", missing)
        ok = False
    else:
        print(f"COMDLG32.DLL (loaded at run time): {' '.join(sorted(COMDLG32_DYNAMIC))}")
    missing = [f for f in sorted(GDI32_DYNAMIC) if b"\0" + f.encode() + b"\0" not in data]
    if b"GDI32.DLL\0" not in data or missing:
        print("FAIL: the dynamically resolved GDI functions differ from the list:", missing)
        ok = False
    else:
        print(f"GDI32.DLL (resolved at run time): {' '.join(sorted(GDI32_DYNAMIC))}")
    lines = disassemble(path)
    tables = jump_tables(lines)
    if tables:
        lines = []
        pieces = [(None, tables[0][0])] + [(tables[i][1], tables[i + 1][0] if i + 1 < len(tables) else None)
                                           for i in range(len(tables))]
        for start, stop in pieces:
            if start is None or stop is None or start < stop:
                lines += disassemble(path, start, stop)
    found = {}
    for _, _, m in lines:
        if m and FORBIDDEN.match(m) and m not in NOT_FORBIDDEN:
            found[m] = found.get(m, 0) + 1
    note = (f" ({len(tables)} switch jump tables, {sum(b - a for a, b in tables)} bytes, left out)"
            if tables else "")
    if found:
        print("FAIL: instructions beyond the 486/387:", found, note)
        ok = False
    else:
        print("instructions: nothing beyond the 486 and 387 sets" + note)
    with open(path, "rb") as f:
        data = f.read()
    missing = [k for k, v in NOTICES.items() if v not in data]
    if missing:
        print("FAIL: notices missing:", ", ".join(missing))
        ok = False
    else:
        print("notices: " + ", ".join(NOTICES) + " present")
    print("RESULT:", "ok" if ok else "FAILED")
    return 0 if ok else 1



def disassemble(path, start=None, stop=None):
    """(address, bytes, mnemonic or None) for each line of objdump's disassembly."""
    cmd = ["objdump", "-d"]
    if start is not None:
        cmd.append(f"--start-address={start:#x}")
    if stop is not None:
        cmd.append(f"--stop-address={stop:#x}")
    dis = subprocess.run(cmd + [path], capture_output=True, text=True,
                         env={"LC_ALL": "C"}).stdout
    out = []
    for line in dis.splitlines():
        parts = line.split("\t")
        if len(parts) < 2 or not parts[0].strip().endswith(":"):
            continue
        try:
            addr = int(parts[0].strip()[:-1], 16)
            raw = bytes.fromhex(parts[1].replace(" ", ""))
        except ValueError:
            continue
        m = parts[2].split()[0] if len(parts) >= 3 and parts[2].strip() else None
        out.append((addr, raw, m))
    return out


def jump_tables(lines):
    """[(start, end)] of the switch jump tables: targets of an indexed jmp, as long as
    their dwords point into the disassembled code."""
    mem = {}
    for addr, raw, _ in lines:
        for i, b in enumerate(raw):
            mem[addr + i] = b
    if not mem:
        return []
    lo, hi = min(mem), max(mem)
    starts = set()
    for addr, raw, m in lines:
        if m == "jmp" and len(raw) == 7 and raw[:2] == b"\xff\x24" and raw[2] & 0xC7 == 0x85:
            starts.add(int.from_bytes(raw[3:7], "little"))
    tables = []
    for t in sorted(starts):
        end = t
        while all(end + i in mem for i in range(4)):
            v = int.from_bytes(bytes(mem[end + i] for i in range(4)), "little")
            if not lo <= v <= hi:
                break
            end += 4
        if end > t:
            tables.append((t, end))
    merged = []
    for a, b in tables:
        if merged and a <= merged[-1][1]:
            merged[-1] = (merged[-1][0], max(b, merged[-1][1]))
        else:
            merged.append((a, b))
    return merged


if __name__ == "__main__":
    sys.exit(main())
