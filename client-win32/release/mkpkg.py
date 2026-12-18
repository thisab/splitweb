#!/usr/bin/env python3
"""Assemble a licensing-complete release-candidate package of the Win32 client
(docs/RELEASING.md section 4, D-157). Nothing is published: the package is written below
the configuration's build directory, as a directory and a zip of it.

The third-party components are taken from the link map, not from the JPEG setting alone,
and must agree with it: the Open Watcom C runtime (clib3r.lib modules), zlib (inflate.obj),
IJG libjpeg 9f or libjpeg-turbo 3.2.1 (their decoder objects), the libjpeg-turbo MMX
objects (Zlib) and sw_pal8_inverse.obj (derived from libjpeg-turbo jquant2.c, IJG), which is
linked in every configuration. Every text file is written with CRLF line endings.

Usage:
  python3 release/mkpkg.py --exe B/SPLITWEB.EXE --map B/splitweb.map --jpeg CFG \
      --owpl WATCOM/license.txt --banner "COMPILER BANNER" --out B/release \
      [--source-rev REV]

Without --source-rev the package is a release candidate of the executable just built, and
BUILD.TXT names the current revision. With --source-rev the package is the public release of
an executable already built and measured (D-209, D-210): BUILD.TXT names REV as the
executable's source revision and the current revision, which must be clean, as the revision
the package was made at.
"""
import argparse
import datetime
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
CLIENT = os.path.dirname(HERE)
ROOT = os.path.dirname(CLIENT)
TP = os.path.join(ROOT, "third_party")

# license.txt of the pinned Open Watcom toolchain (THIRD_PARTY.md, D-132): checked so that
# OWPL.TXT is the licence of the runtime actually linked.
OWPL_SHA256 = "b5e6676779126951c3bf84547b577ec7370b073791ca6072aa5568c62a2d7aef"
OW_SOURCE = "https://github.com/open-watcom/open-watcom-v2/tree/863c45c6e5a507a5466c38fbbb7cf1171b23c5f8"
IJG_ACK = "This software is based in part on the work of the Independent JPEG Group."

TURBO_OBJS = {"jdlhuff.obj", "jdphuff.obj", "jdapistd-8.obj"}
IJG9F_OBJS = {"jdarith.obj", "jdapistd.obj"}
MMX_OBJS = {"jdcolor-mmx.obj", "jdsample-mmx.obj", "jdmerge-mmx.obj", "jidctint-mmx.obj",
            "jidctfst-mmx.obj", "jidctred-mmx.obj"}


def die(msg):
    sys.exit("mkpkg: " + msg)


def read_text(path):
    with open(path, "rb") as f:
        return f.read().decode("utf-8").replace("\r\n", "\n")


def crlf(text):
    return text.replace("\r\n", "\n").replace("\n", "\r\n").encode("utf-8")


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def map_components(map_path):
    """Object and library module names from an Open Watcom link map."""
    objs, libs = set(), set()
    for line in read_text(map_path).split("\n"):
        m = re.match(r"Module: (.+)$", line)
        if not m:
            continue
        name = m.group(1)
        lib = re.match(r"(.*[\\/])?([^\\/(]+\.lib)\(", name)
        if lib:
            libs.add(lib.group(2).lower())
        else:
            objs.add(re.sub(r"\(.*$", "", name).lower())
    comp = {
        "owrt": "clib3r.lib" in libs,
        "zlib": "inflate.obj" in objs,
        "turbo": TURBO_OBJS <= objs,
        "ijg9f": IJG9F_OBJS <= objs,
        "mmx": MMX_OBJS <= objs,
        "pal8inv": "sw_pal8_inverse.obj" in objs,
        # the 8-bit-only libjpeg-turbo link (D-166): the compatibility unit, and any 12-bit,
        # 16-bit or lossless module that must not be linked with it
        "jprec": "sw_jprec.obj" in objs,
        "wide": sorted(o for o in objs if re.search(r"-1[26]\.obj$", o)
                       or o in ("jdlossls-8.obj", "jddiffct-8.obj")),
    }
    comp["libs"] = sorted(libs)
    return comp


def check_config(comp, jpeg):
    want = {"ijg": (False, True, False), "turbo": (True, False, False),
            "turbo-mmx": (True, False, True)}[jpeg]
    got = (comp["turbo"], comp["ijg9f"], comp["mmx"])
    if got != want:
        die("link map does not match JPEG=%s (turbo, ijg9f, mmx = %s)" % (jpeg, got))
    if comp["jprec"] != comp["turbo"] or comp["wide"]:
        die("link map does not show the 8-bit-only libjpeg-turbo link (D-166): sw_jprec %s, "
            "12/16-bit or lossless modules %s" % (comp["jprec"], comp["wide"]))
    if not comp["owrt"]:
        die("link map shows no Open Watcom runtime (clib3r.lib); notices would be wrong")
    unexpected = [l for l in comp["libs"] if l not in ("clib3r.lib", "kernel32.lib", "user32.lib",
                                                       "gdi32.lib")]
    if unexpected:
        die("unreviewed libraries in the link map: %s (docs/RELEASING.md section 3)" % unexpected)


def legal_issues(readme_path):
    """The LEGAL ISSUES section of an IJG README, unaltered."""
    text = read_text(readme_path)
    m = re.search(r"\nLEGAL ISSUES\n=+\n(.*?)\n\n\n[A-Z][A-Z ]+\n=+\n", text, re.S)
    if not m:
        die("no LEGAL ISSUES section in " + os.path.relpath(readme_path, ROOT))
    return "LEGAL ISSUES\n============\n" + m.group(1).rstrip() + "\n"


def version_label():
    text = read_text(os.path.join(CLIENT, "src", "sw_win.h"))
    m = re.search(r'#define SWW_VERSION "([^"]+)"', text)
    if not m:
        die("no SWW_VERSION in src/sw_win.h")
    return m.group(1)


def source_revision():
    try:
        rev = subprocess.check_output(["git", "-C", ROOT, "rev-parse", "--short=12", "HEAD"],
                                      text=True).strip()
        dirty = subprocess.call(["git", "-C", ROOT, "diff", "--quiet", "HEAD", "--"]) != 0
    except (OSError, subprocess.CalledProcessError):
        die("the source revision cannot be determined (git)")
    return rev + ("-dirty" if dirty else "")


def pe_timestamp(exe):
    off = struct.unpack_from("<I", exe, 0x3C)[0]
    if exe[off:off + 4] != b"PE\0\0":
        die("not a PE executable")
    t = struct.unpack_from("<I", exe, off + 8)[0]
    return datetime.datetime.fromtimestamp(t, datetime.timezone.utc)


def notice_text(label, jpeg, comp):
    p = []
    p.append("Splitweb %s for Windows 9x: licences and notices\n" % label)
    p.append("=" * 72 + "\n\n")
    p.append("Build identity: BUILD.TXT. Hashes: SHA256SUMS.TXT.\n\n")
    p.append("1. Splitweb\n\n"
             "Splitweb's own code: Copyright (c) 2026 Thiago Silva, released under the MIT\n"
             "License (LICENSE.TXT). The program also contains the third-party components\n"
             "below. They are not covered by the MIT License and remain under their own\n"
             "licences.\n\n")
    p.append("2. Open Watcom C runtime (Sybase Open Watcom Public License 1.0)\n\n"
             "This program contains portions of the Open Watcom C runtime library, linked\n"
             "unmodified. Those portions are not covered by the MIT License: they remain\n"
             "under the Sybase Open Watcom Public License version 1.0 (OWPL.TXT), and any\n"
             "terms that differ from it are offered by the Splitweb author alone and not by\n"
             "any other party. The Source Code of these portions is available under that\n"
             "licence from:\n"
             "  %s (directory bld/clib)\n"
             "The same notice is in the program itself (Help, About).\n\n"
             "Runtime copyright notices: \"Open Watcom C/C++32 Run-Time system. Copyright (c)\n"
             "Open Watcom Contributors 2002-2026. Portions Copyright (C) Sybase, Inc.\n"
             "1988-2002.\" The runtime source files carry \"Copyright (c) 2002-<year> The\n"
             "Open Watcom Contributors. All Rights Reserved.\" and \"Portions Copyright (c)\n"
             "1983-2002 Sybase, Inc. All Rights Reserved.\"\n\n"
             "Toolchain: Open Watcom C/C++ 2.0 beta, release 2026-12-05-Build. The source\n"
             "revision above is inferred from upstream release evidence (a dated-release\n"
             "match); it is not confirmed by an independent rebuild of the toolchain.\n\n"
             "Any use (including without limitation reproduction, modification or\n"
             "distribution) of this software constitutes acceptance of the Sybase Open\n"
             "Watcom Public License 1.0 for the Open Watcom runtime portions (Covered Code).\n"
             "Do not use the Covered Code in any manner if you do not accept all of the\n"
             "terms and conditions of that licence.\n\n" % OW_SOURCE)
    n = 3
    if comp["ijg9f"] or comp["turbo"] or comp["pal8inv"]:
        p.append("%d. Independent JPEG Group software\n\n%s\n\n" % (n, IJG_ACK))
        if comp["turbo"]:
            p.append("JPEG decoding uses libjpeg-turbo 3.2.1: the libjpeg API library, under the\n"
                     "IJG License%s. Its README.ijg and LICENSE.md are included as\n"
                     "JPEG-IJG.TXT and JPEG-LIC.TXT.\n\n" % (
                         ",\nand its original-MMX routines, under the zlib License" if comp["mmx"] else ""))
        if comp["ijg9f"]:
            p.append("JPEG decoding uses IJG libjpeg 9f (IJG License). Its README is included\n"
                     "as IJG-9F.TXT.\n\n")
        if comp["pal8inv"]:
            p.append("The palette mapping module sw_pal8_inverse.c is derived from libjpeg-turbo\n"
                     "3.2.1 jquant2.c (Copyright (C) 1991-1996, Thomas G. Lane; libjpeg-turbo\n"
                     "Modifications: Copyright (C) 2009, 2014-2015, 2020, 2022-2023, D. R.\n"
                     "Commander; Splitweb Modifications: Copyright (C) 2026, Thiago Silva) and is\n"
                     "under the IJG License, not the MIT License. libjpeg-turbo's README.ijg and\n"
                     "LICENSE.md are included as JPEG-IJG.TXT and JPEG-LIC.TXT.\n\n")
        if comp["turbo"] or comp["pal8inv"]:
            p.append("The IJG terms, from libjpeg-turbo's README.ijg (JPEG-IJG.TXT):\n\n")
            p.append(legal_issues(os.path.join(TP, "libjpeg-turbo", "README.ijg")) + "\n")
        if comp["ijg9f"]:
            p.append("The IJG terms, from IJG libjpeg 9f's README (IJG-9F.TXT):\n\n")
            p.append(legal_issues(os.path.join(TP, "libjpeg", "README")) + "\n")
        n += 1
    if comp["mmx"]:
        p.append("%d. libjpeg-turbo SIMD routines (zlib License)\n\n"
                 "The original-MMX decoder routines of libjpeg-turbo 3.2.1 (Copyright 2009\n"
                 "Pierre Ossman for Cendio AB; Copyright (C) D. R. Commander; based on the x86\n"
                 "SIMD extension for IJG JPEG library, Copyright (C) 1999-2006, MIYASAKA\n"
                 "Masaru) are under the zlib License; see JPEG-LIC.TXT.\n\n" % n)
        n += 1
    if comp["zlib"]:
        p.append("%d. zlib 1.3.2 (inflate)\n\n" % n)
        p.append(read_text(os.path.join(TP, "zlib", "LICENSE")).rstrip() + "\n\n")
        n += 1
    return "".join(p)


def readme_text(label):
    return read_text(os.path.join(HERE, "README.TXT")).replace("@VERSION@", label)


CANDIDATE = ("Not a release: a release-candidate package built locally. Publication needs the\n"
             "maintainer's explicit approval (docs/RELEASING.md).\n")
PREVIEW = ("Public preview %s (protocol 0.5, experimental). The executable is the one measured\n"
           "on the test machine; it was not rebuilt for the release (docs/DECISIONS.md D-209,\n"
           "D-210). Requirements, and the tested and untested configurations: README.TXT.\n")


def build_text(label, jpeg, rev, banner, exe, comp, packaged=None):
    parts = ["Open Watcom C runtime (clib3r.lib, unmodified)"]
    if comp["zlib"]:
        parts.append("zlib 1.3.2 inflate subset")
    if comp["turbo"]:
        parts.append("libjpeg-turbo 3.2.1 decoder subset" + (" with original-MMX routines"
                                                            if comp["mmx"] else ""))
    if comp["ijg9f"]:
        parts.append("IJG libjpeg 9f decoder subset")
    if comp["pal8inv"]:
        parts.append("sw_pal8_inverse.c (derived from libjpeg-turbo 3.2.1 jquant2.c)")
    revs = rev if packaged is None else (
        "%s (the executable's source)\nPackaged at     %s" % (rev, packaged))
    return ("Splitweb client build\n=====================\n\n"
            "Version label   %s\n"
            "Source revision %s\n"
            "JPEG decoder    JPEG=%s\n"
            "Compiler        %s\n"
            "Executable      SPLITWEB.EXE, %d bytes, SHA-256 %s\n"
            "PE time stamp   %s\n"
            "Linked third-party code (from the link map):\n%s\n%s") % (
                label, revs, jpeg, banner, len(exe), sha256(exe),
                pe_timestamp(exe).strftime("%Y-%m-%d %H:%M:%S UTC"),
                "".join("  - %s\n" % x for x in parts),
                CANDIDATE if packaged is None else PREVIEW % label)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", required=True)
    ap.add_argument("--map", required=True)
    ap.add_argument("--jpeg", required=True, choices=("ijg", "turbo", "turbo-mmx"))
    ap.add_argument("--owpl", required=True, help="the toolchain's license.txt")
    ap.add_argument("--banner", required=True, help="the compiler's version banner")
    ap.add_argument("--out", required=True, help="output directory, below client-win32/build")
    ap.add_argument("--source-rev", help="the source revision of an executable already built "
                    "and measured: package it as the public release (D-210)")
    a = ap.parse_args()

    out = os.path.realpath(a.out)
    build = os.path.realpath(os.path.join(CLIENT, "build"))
    if not out.startswith(build + os.sep) or "manual-net" in out.split(os.sep):
        die("the package goes below client-win32/build and never into manual-net")

    comp = map_components(a.map)
    check_config(comp, a.jpeg)
    owpl = open(a.owpl, "rb").read()
    if sha256(owpl) != OWPL_SHA256:
        die("license.txt is not the pinned toolchain's (THIRD_PARTY.md)")
    with open(a.exe, "rb") as f:
        exe = f.read()
    label, rev = version_label(), source_revision()
    packaged = None
    if a.source_rev:
        if not re.fullmatch(r"[0-9a-f]{12}", a.source_rev):
            die("--source-rev takes a 12-digit abbreviated revision")
        if rev.endswith("-dirty"):
            die("a release package is made from a clean tree")
        packaged, rev = rev, a.source_rev
    banner = re.sub(r"\s+", " ", a.banner).strip()

    files = {
        "SPLITWEB.EXE": exe,
        "SPLITWEB.INI": crlf(read_text(os.path.join(HERE, "SPLITWEB.INI"))),
        "README.TXT": crlf(readme_text(label)),
        "LICENSE.TXT": crlf(read_text(os.path.join(ROOT, "LICENSE"))),
        "OWPL.TXT": crlf(owpl.decode("latin-1")),
        "NOTICE.TXT": crlf(notice_text(label, a.jpeg, comp)),
        "BUILD.TXT": crlf(build_text(label, a.jpeg, rev, banner, exe, comp, packaged)),
    }
    if comp["turbo"] or comp["pal8inv"]:
        files["JPEG-IJG.TXT"] = crlf(read_text(os.path.join(TP, "libjpeg-turbo", "README.ijg")))
        files["JPEG-LIC.TXT"] = crlf(read_text(os.path.join(TP, "libjpeg-turbo", "LICENSE.md")))
    if comp["ijg9f"]:
        files["IJG-9F.TXT"] = crlf(read_text(os.path.join(TP, "libjpeg", "README")))
    files["SHA256SUMS.TXT"] = crlf("".join("%s  %s\n" % (sha256(files[n]), n)
                                           for n in sorted(files)))

    name = ("splitweb-%s-%s-%s" % (label, a.jpeg, rev) if packaged is None
            else "splitweb-%s-win9x" % label)
    pkg = os.path.join(out, name)
    if os.path.exists(pkg):
        shutil.rmtree(pkg)
    os.makedirs(pkg)
    for n, data in files.items():
        with open(os.path.join(pkg, n), "wb") as f:
            f.write(data)
    zpath = pkg + ".zip"
    stamp = pe_timestamp(exe).timetuple()[:6]
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
        for n in sorted(files):
            info = zipfile.ZipInfo(name + "/" + n, date_time=stamp)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            z.writestr(info, files[n])
    print("mkpkg: %s (%d files)" % (os.path.relpath(zpath, CLIENT), len(files)))
    print(zpath)


if __name__ == "__main__":
    main()
