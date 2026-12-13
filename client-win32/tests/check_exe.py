"""Static checks of the Win32 client executable (milestone 2.5c).

Usage: python3 check_exe.py SPLITWEB.EXE [--map SPLITWEB.MAP] [--jpeg ijg|turbo|turbo-mmx]

1. Imports: every DLL is one of a clean Windows 95 installation's that this phase
   allows, and every imported function is on the list below of functions present in
   the original Windows 95. The list is this project's record of what was checked,
   not a general reference: a new import fails the check until it is reviewed and added.
2. Instructions (tests/isa486.py): an allow-list of the 486 integer and 387 sets (D-064).
   Only the CODE segments of the linker map are decoded (SPLITWEB.MAP next to the
   executable, or --map); jump tables and NUL-ended text inside them are left out by
   structural rules that cannot hide a later instruction (see isa486.py). Every other
   decoded instruction must be on the list, with 486/387 registers only; later
   instructions, unknown mnemonics, undecodable bytes and stray prefixes fail and are
   reported with their address and symbol. Ambiguous 486 instructions must independently
   match a reviewed OpenWatcom archive member, offset and byte sequence. objdump's decoding is
   trusted; data in code that is neither a recognised jump table nor text is decoded and
   reported if it leaves the list.
   Dispatched regions (D4), with --jpeg turbo-mmx only: the .text contributions of the six
   libjpeg-turbo MMX objects (MMX_MODULES) are checked against 486 integer + original MMX, and
   every RET in them must follow an EMMS once MMX state is dirty (a linear scan from each map
   symbol, isa486.emms_problems); the _TEXT contribution of sw_cpu.obj may also hold CPUID. The
   MMX objects must be present exactly when --jpeg turbo-mmx is given, and every other byte
   of code is held to the 486/387 list, so MMX or CPUID anywhere else fails. That the regions
   are reached only after CPUID reports MMX is the library's dispatch (src/sw_jsimd.c,
   src/sw_cpu.c), tested on the host and under emulation, not by this static check.

3. Notices (D-018): the executable contains the Open Watcom runtime's own copyright
   string and Splitweb's OWPL source-availability notice with the pinned source URL,
   each as one contiguous string.

Exit status 0 if every check passes, 1 otherwise.
"""
import os
import re
import struct
import sys

import isa486


def reviewed_ambiguities():
    """Reviewed sites from the pinned OpenWatcom runtime (D-132)."""
    reviewed = set()
    with open(os.path.join(os.path.dirname(__file__), "watcom_isa_ambiguities.txt"), encoding="ascii") as f:
        for line in f:
            entry = line.split("#", 1)[0].split()
            if entry:
                archive, member, segment, offset, mnemonic, raw = entry
                reviewed.add((archive, member, segment, int(offset, 16), mnemonic, raw))
    return reviewed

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

# the libjpeg-turbo MMX objects of JPEG=turbo-mmx (third_party/codecs.mk) and the CPU check
MMX_MODULES = {"jdcolor-mmx.obj", "jdsample-mmx.obj", "jdmerge-mmx.obj", "jidctint-mmx.obj",
               "jidctfst-mmx.obj", "jidctred-mmx.obj"}
CPUID_MODULE = "sw_cpu.obj"

# the decoder notice of each JPEG configuration (src/main.c); IJG has none of its own
DECODER_NOTICES = {
    "turbo": b"Scalar JPEG backend: libjpeg-turbo 3.2.1.",
    "turbo-mmx": b"JPEG backend: libjpeg-turbo 3.2.1 with run-time MMX (scalar fallback).",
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
        SetFilePointer SetHandleCount SetLastError SetStdHandle SetUnhandledExceptionFilter Sleep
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
        LoadCursorA LoadIconA MessageBoxA MoveWindow PeekMessageA PostMessageA PostQuitMessage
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

# Not imported either: the Windows 9x memory advisor (src/memadv.c, D5.2) loads
# ADVAPI32.DLL at run time and resolves these registry functions, all present in
# the ADVAPI32.DLL of original Windows 95 (KB174631).
ADVAPI32_DYNAMIC = {"RegCloseKey", "RegOpenKeyExA", "RegQueryValueExA"}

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

def pe_image(path):
    """image(address, n): the bytes of the PE image at a virtual address."""
    data = open(path, "rb").read()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    base = struct.unpack_from("<I", data, pe + 24 + 28)[0]
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    optsize = struct.unpack_from("<H", data, pe + 20)[0]
    secs = []
    for i in range(nsec):
        o = pe + 24 + optsize + 40 * i
        vsize, va, raw_size, raw = struct.unpack_from("<IIII", data, o + 8)
        secs.append((base + va, min(vsize, raw_size), raw))

    def image(a, n):
        for va, size, raw in secs:
            if va <= a < va + size:
                n = min(n, va + size - a)
                return data[raw + a - va:raw + a - va + n]
        return b""
    return image


def base_relocations(path):
    """The set of virtual addresses of the IMAGE_REL_BASED_HIGHLOW base relocations, read from
    the relocation directory (whose section may have a virtual size of 0 in OpenWatcom
    output: read through the file), or None when the image has none."""
    data = open(path, "rb").read()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    base = struct.unpack_from("<I", data, pe + 24 + 28)[0]
    rva, size = struct.unpack_from("<II", data, pe + 24 + 96 + 5 * 8)
    if not rva or not size:
        return None
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    optsize = struct.unpack_from("<H", data, pe + 20)[0]
    blob = None
    for i in range(nsec):
        o = pe + 24 + optsize + 40 * i
        vsize, va, raw_size, raw = struct.unpack_from("<IIII", data, o + 8)
        if va <= rva < va + max(vsize, raw_size):
            blob = data[raw + rva - va:raw + rva - va + size]
    if blob is None or len(blob) < size:
        raise SystemExit("FAIL: the relocation directory is outside the file's sections")
    out, i = set(), 0
    while i + 8 <= size:
        page, block = struct.unpack_from("<II", blob, i)
        if block < 8 or i + block > size:
            raise SystemExit(f"FAIL: malformed relocation block at {i:#x}")
        for k in range((block - 8) // 2):
            e = struct.unpack_from("<H", blob, i + 8 + 2 * k)[0]
            if e >> 12 == 3:            # IMAGE_REL_BASED_HIGHLOW
                out.add(base + page + (e & 0xFFF))
            elif e >> 12 != 0:          # 0: padding
                raise SystemExit(f"FAIL: relocation type {e >> 12} not expected in a Win32 image")
        i += block
    return out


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
    jpeg = sys.argv[sys.argv.index("--jpeg") + 1] if "--jpeg" in sys.argv else "ijg"
    if jpeg not in ("ijg", "turbo", "turbo-mmx"):
        raise SystemExit(f"FAIL: unknown --jpeg {jpeg}")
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
    missing = [f for f in sorted(ADVAPI32_DYNAMIC) if b"\0" + f.encode() + b"\0" not in data]
    if b"ADVAPI32.DLL\0" not in data or missing:
        print("FAIL: the dynamically loaded registry functions differ from the list:", missing)
        ok = False
    else:
        print(f"ADVAPI32.DLL (loaded at run time): {' '.join(sorted(ADVAPI32_DYNAMIC))}")
    missing = [f for f in sorted(GDI32_DYNAMIC) if b"\0" + f.encode() + b"\0" not in data]
    if b"GDI32.DLL\0" not in data or missing:
        print("FAIL: the dynamically resolved GDI functions differ from the list:", missing)
        ok = False
    else:
        print(f"GDI32.DLL (resolved at run time): {' '.join(sorted(GDI32_DYNAMIC))}")
    map_path = sys.argv[sys.argv.index("--map") + 1] if "--map" in sys.argv else \
        os.path.join(os.path.dirname(path), "splitweb.map")
    if not os.path.exists(map_path):
        print(f"FAIL: linker map {map_path} not found: the code segments are unknown")
        ok = False
    else:
        try:
            ranges, syms, contributions = isa486.map_code(map_path)
        except ValueError as exc:
            raise SystemExit(f"FAIL: {exc}") from exc
        mmx_build = jpeg == "turbo-mmx"
        regions = []
        present = {c[3] for c in contributions if c[3] in MMX_MODULES}
        if present != (MMX_MODULES if mmx_build else set()):
            print(f"FAIL: MMX objects linked: {sorted(present) or 'none'}; expected "
                  f"{'all six' if mmx_build else 'none'}")
            ok = False
        if mmx_build:
            regions = [(a, b, "mmx") for a, b, _, mod, seg in contributions
                       if mod in MMX_MODULES and seg == ".text"]
            regions += [(a, b, "cpuid") for a, b, _, mod, seg in contributions
                        if mod == CPUID_MODULE and seg == "_TEXT"]
        relocs = base_relocations(path)
        if relocs is None:
            # the byte-level jump-table discovery needs them: an image without relocations is
            # not checked with the weaker rule
            raise SystemExit("FAIL: the executable has no base relocations")
        r = isa486.check(path, ranges, pe_image(path), regions=regions, relocs=relocs,
                         boundaries={c[0] for c in contributions})
        n = sum(r["counts"].values())
        if n == 0:
            raise SystemExit("FAIL: the map selected no instructions in this executable")
        tables = [d for d in r["data"] if "jump" in d[2]]
        texts = [d for d in r["data"] if "text" in d[2]]
        print(f"instructions: {n} decoded in {len(ranges)} code segments "
              f"({sum(e - s for s, e in ranges)} bytes); left out: {len(tables)} jump tables "
              f"({sum(b - a for a, b, _ in tables)} bytes), {len(texts)} text runs "
              f"({sum(b - a for a, b, _ in texts)} bytes)")
        print(f"jump tables: {len(r['tables'])} confirmed by a decoded indexing jump "
              f"({len(r['sites'])} relocated indexing sites found in the bytes, "
              f"{len(relocs)} base relocations); {len(r['unconfirmed'])} candidates not confirmed, decoded as code")
        if r["problems"]:
            ok = False
            print(f"FAIL: {len(r['problems'])} instructions outside the 486/387 allow-list:")
            for addr, kind, mn, text in r["problems"][:40]:
                print(f"  {addr:#010x} {kind:8} {text}    [{isa486.symbol_at(syms, addr)}]")
        else:
            print("instructions: all on the 486/387 allow-list"
                  + (" (the dispatched regions: on their own lists)" if regions else ""))
        if r["ambiguous"]:
            reviewed = reviewed_ambiguities()
            matched = 0
            for addr, mnemonic, raw in r["ambiguous"]:
                site = isa486.ambiguity_site(addr, mnemonic, raw, contributions)
                if site in reviewed:
                    matched += 1
                else:
                    ok = False
                    print(f"FAIL: unreviewed ambiguous instruction {addr:#010x} {mnemonic} {raw.hex()} "
                          f"[{isa486.symbol_at(syms, addr)}; {site}]")
            print(f"ambiguous: {matched} of {len(r['ambiguous'])} match reviewed OpenWatcom locations")
        if mmx_build:
            mmx_r = [(a, b) for a, b, k in regions if k == "mmx"]
            in_mmx = [ln for ln in r["lines"] if any(a <= ln[0] < b for a, b in mmx_r)]
            starts = [a for a, _, mod in syms if mod in MMX_MODULES]
            n_mmx = sum(1 for _, _, t in in_mmx if isa486.classify(t)[0] != "ok")
            n_cpuid = sum(1 for _, _, t in r["lines"] if isa486.classify(t, "cpuid")[1] == "cpuid")
            print(f"MMX regions: {len(mmx_r)} contributions ({sum(b - a for a, b in mmx_r)} bytes), "
                  f"{len(in_mmx)} instructions, {n_mmx} of them MMX, {len(starts)} functions; "
                  f"CPUID: {n_cpuid} in {CPUID_MODULE}")
            bad = isa486.emms_problems(in_mmx, starts)
            if bad or not starts or not n_mmx or not n_cpuid:
                ok = False
                print(f"FAIL: MMX regions: {len(bad)} RETs with MMX state and no EMMS"
                      + "".join(f"\n  {a:#010x} {t}" for a, t in bad[:20]))
            else:
                print("MMX regions: original MMX only; EMMS before every RET after MMX")
    with open(path, "rb") as f:
        data = f.read()
    missing = [k for k, v in NOTICES.items() if v not in data]
    found = {k for k, v in DECODER_NOTICES.items() if v in data}
    if found != ({jpeg} if jpeg in DECODER_NOTICES else set()):
        print(f"FAIL: decoder notice does not match {jpeg}: found {sorted(found) or 'none'}")
        ok = False
    if missing:
        print("FAIL: notices missing:", ", ".join(missing))
        ok = False
    else:
        print("notices: " + ", ".join(NOTICES) + " present")
    print("RESULT:", "ok" if ok else "FAILED")
    return 0 if ok else 1



if __name__ == "__main__":
    sys.exit(main())
