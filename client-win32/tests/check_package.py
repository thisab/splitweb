#!/usr/bin/env python3
"""Check a release-candidate package of the Win32 client from the produced zip itself
(docs/RELEASING.md section 4, D-157): the files required by the components actually linked
(from the link map), their content against the tracked and vendored sources, CRLF line
endings, SHA256SUMS.TXT, BUILD.TXT against the executable, the executable's own notices,
and no private data. Prints one problem per line and "RESULT: ok" or "RESULT: FAIL".

Usage:
  python3 tests/check_package.py PKG.zip --exe B/SPLITWEB.EXE --map B/splitweb.map \
      --jpeg CFG --owpl WATCOM/license.txt [--selftest]

--selftest also builds defective copies of the package in memory (each required file
missing, notices removed, LF line endings, a wrong hash, an extra file, a private path)
and fails unless the check rejects every one of them.
"""
import getpass
import hashlib
import io
import os
import re
import socket
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
CLIENT = os.path.dirname(HERE)
ROOT = os.path.dirname(CLIENT)
TP = os.path.join(ROOT, "third_party")
sys.path.insert(0, os.path.join(CLIENT, "release"))
sys.path.insert(0, HERE)
import mkpkg      # noqa: E402  (same directory layout, same component rules)
import check_exe  # noqa: E402

BASE = ["SPLITWEB.EXE", "SPLITWEB.INI", "README.TXT", "LICENSE.TXT", "OWPL.TXT", "NOTICE.TXT",
        "BUILD.TXT", "SHA256SUMS.TXT"]


def norm(data):
    return data.replace(b"\r\n", b"\n")


def text_of(path):
    with open(path, "rb") as f:
        return norm(f.read())


def required(comp):
    names = list(BASE)
    if comp["turbo"] or comp["pal8inv"]:
        names += ["JPEG-IJG.TXT", "JPEG-LIC.TXT"]
    if comp["ijg9f"]:
        names.append("IJG-9F.TXT")
    return names


def private_markers():
    marks = [b"/home/", b"/Users/", b"C:\\Users", b"\\\\", b"scene.invalid", b".local-records",
             b"w9xrun"]
    for v in (getpass.getuser(), socket.gethostname()):
        if v and len(v) >= 3:
            marks.append(v.encode())
    return marks


def check(files, exe, comp, jpeg, owpl):
    """files: name -> bytes. Returns the list of problems."""
    bad = []
    names = required(comp)
    for n in names:
        if n not in files:
            bad.append("missing " + n)
    for n in files:
        if n not in names:
            bad.append("unexpected file " + n)
    if bad:
        return bad
    for n, d in files.items():
        if n.endswith((".TXT", ".INI")) and d.count(b"\n") != d.count(b"\r\n"):
            bad.append(n + ": not CRLF throughout")
    sums = {}
    for line in norm(files["SHA256SUMS.TXT"]).decode().splitlines():
        h, _, n = line.partition("  ")
        sums[n] = h
    for n in names:
        if n != "SHA256SUMS.TXT" and sums.get(n) != hashlib.sha256(files[n]).hexdigest():
            bad.append("SHA256SUMS.TXT: wrong or missing hash for " + n)
    if files["SPLITWEB.EXE"] != exe:
        bad.append("SPLITWEB.EXE differs from the executable built")
    for what, s in check_exe.NOTICES.items():
        if s not in files["SPLITWEB.EXE"]:
            bad.append("SPLITWEB.EXE lacks the %s" % what)
    if norm(files["LICENSE.TXT"]) != text_of(os.path.join(ROOT, "LICENSE")):
        bad.append("LICENSE.TXT is not the repository's MIT LICENSE")
    if hashlib.sha256(owpl).hexdigest() != mkpkg.OWPL_SHA256 or norm(files["OWPL.TXT"]) != norm(owpl):
        bad.append("OWPL.TXT is not the pinned toolchain's license.txt")
    upstream = {"JPEG-IJG.TXT": ("libjpeg-turbo", "README.ijg"),
                "JPEG-LIC.TXT": ("libjpeg-turbo", "LICENSE.md"),
                "IJG-9F.TXT": ("libjpeg", "README")}
    for n, (d, f) in upstream.items():
        if n in files and norm(files[n]) != text_of(os.path.join(TP, d, f)):
            bad.append(n + " is not the vendored upstream " + f)
    notice = norm(files["NOTICE.TXT"]).decode("utf-8")
    musts = [
        ("MIT scope", "released under the MIT\nLicense (LICENSE.TXT)"),
        ("OWPL scope", "under the Sybase Open Watcom Public License version 1.0 (OWPL.TXT)"),
        ("OWPL 2.2(e) statement", "offered by the Splitweb author alone"),
        ("OWPL source location", mkpkg.OW_SOURCE),
        ("runtime copyright", "Portions Copyright (C) Sybase, Inc.\n1988-2002."),
        ("OWPL 2.1(c) acceptance statement", "constitutes acceptance of the Sybase Open\nWatcom Public License 1.0"),
        ("OWPL 2.1(c) instruction", "Do not use the Covered Code in any manner if you do not accept"),
    ]
    if comp["turbo"] or comp["ijg9f"] or comp["pal8inv"]:
        musts.append(("IJG acknowledgement", mkpkg.IJG_ACK))
    if comp["turbo"] or comp["pal8inv"]:
        musts.append(("IJG terms (libjpeg-turbo)",
                      mkpkg.legal_issues(os.path.join(TP, "libjpeg-turbo", "README.ijg"))))
    if comp["ijg9f"]:
        musts.append(("IJG terms (libjpeg 9f)", mkpkg.legal_issues(os.path.join(TP, "libjpeg", "README"))))
    if comp["pal8inv"]:
        musts.append(("sw_pal8_inverse.c statement", "under the IJG License, not the MIT License"))
    if comp["mmx"]:
        musts.append(("SIMD zlib licence statement", "are under the zlib License"))
    if comp["zlib"]:
        musts.append(("zlib licence", text_of(os.path.join(TP, "zlib", "LICENSE")).decode().rstrip()))
    for what, s in musts:
        if s not in notice:
            bad.append("NOTICE.TXT lacks the " + what)
    readme = norm(files["README.TXT"]).decode("utf-8")
    label = mkpkg.version_label()
    if mkpkg.IJG_ACK not in readme or label not in readme:
        bad.append("README.TXT lacks the IJG acknowledgement or the version label")
    build = norm(files["BUILD.TXT"]).decode("utf-8")
    if ("SHA-256 " + hashlib.sha256(files["SPLITWEB.EXE"]).hexdigest()) not in build \
            or ("JPEG=" + jpeg + "\n") not in build or ("Version label   " + label) not in build:
        bad.append("BUILD.TXT does not describe this executable and configuration")
    for n, d in files.items():
        for m in private_markers():
            if m in (b"\\\\", b"scene.invalid") and not n.endswith((".TXT", ".INI")):
                continue    # binary data may hold the byte pair; the test-script mode of the
                            # program names the reserved fixture host (src/test.c)
            if m in d:
                bad.append("%s contains private or machine-specific data (%r)" % (n, m[:12]))
        if n.endswith((".TXT", ".INI")):
            for ip in re.findall(rb"\b(?:\d{1,3}\.){3}\d{1,3}\b", d):
                if ip not in (b"127.0.0.1",):
                    bad.append("%s contains the address %s" % (n, ip.decode()))
    return bad


def read_zip(path):
    with zipfile.ZipFile(path) as z:
        names = z.namelist()
        tops = {n.split("/", 1)[0] for n in names}
        if len(tops) != 1 or any(n.count("/") != 1 for n in names):
            sys.exit("check_package: the zip must hold one directory of files")
        return {n.split("/", 1)[1]: z.read(n) for n in names}


def selftest(files, exe, comp, jpeg, owpl):
    cases = []
    for n in required(comp):
        f = dict(files)
        del f[n]
        cases.append(("without " + n, f))
    f = dict(files)
    f["NOTICE.TXT"] = files["NOTICE.TXT"].replace(mkpkg.IJG_ACK.encode(), b"")
    cases.append(("NOTICE.TXT without the IJG acknowledgement", f))
    f = dict(files)
    f["NOTICE.TXT"] = files["NOTICE.TXT"].replace(b"offered by the Splitweb author alone", b"")
    cases.append(("NOTICE.TXT without the 2.2(e) statement", f))
    f = dict(files)
    f["OWPL.TXT"] = norm(files["OWPL.TXT"])
    cases.append(("OWPL.TXT with LF endings", f))
    f = dict(files)
    f["SPLITWEB.INI"] = files["SPLITWEB.INI"] + b"\r\n"
    cases.append(("SPLITWEB.INI changed after hashing", f))
    f = dict(files)
    f["SPLITWEB.MAP"] = b"map\r\n"
    cases.append(("an extra file", f))
    f = dict(files)
    f["README.TXT"] = files["README.TXT"] + b"/home/someone/\r\n"
    cases.append(("a private path", f))
    failed = 0
    for what, f in cases:
        if not check(f, exe, comp, jpeg, owpl):
            print("selftest: a package %s was accepted" % what)
            failed += 1
    print("selftest: %d defective packages, %d accepted" % (len(cases), failed))
    return failed == 0


def main():
    args = sys.argv[1:]
    def opt(k):
        if k not in args:
            sys.exit(__doc__)
        return args[args.index(k) + 1]
    zpath = args[0]
    jpeg = opt("--jpeg")
    with open(opt("--exe"), "rb") as f:
        exe = f.read()
    with open(opt("--owpl"), "rb") as f:
        owpl = f.read()
    comp = mkpkg.map_components(opt("--map"))
    mkpkg.check_config(comp, jpeg)
    files = read_zip(zpath)
    bad = check(files, exe, comp, jpeg, owpl)
    for b in bad:
        print("check_package:", b)
    ok = not bad
    print("check_package: %d files: %s" % (len(files), " ".join(sorted(files))))
    if ok and "--selftest" in args:
        ok = selftest(files, exe, comp, jpeg, owpl)
    print("RESULT: ok" if ok else "RESULT: FAIL")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
