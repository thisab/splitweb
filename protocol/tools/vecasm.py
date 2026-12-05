"""Assembler for protocol test vectors (.vec -> .bin).

Knows only primitive encodings, not message meanings, so that the vectors are an
independent check of the decoder. Syntax: directives separated by whitespace, several per line allowed ('#'
starts a comment outside strings):

    #! direction=s2c preamble=yes max_message=65536   (metadata, first line)
    u8 1 2 3          u16 / u32 / i16 / i32 likewise (little-endian); hex or decimal
    raw "W9XB"        bytes of the string, no length prefix
    bstr8 "text"      u8 length + bytes      bstr16 "text"   u16 length + bytes
    hex 00 ff 7a      literal bytes
    frame 0x0201 {    starts a frame: u32 payload length (computed) + u16 opcode
    }                 ends the frame

Strings use Python bytes-literal escapes (\\xNN, \\", \\\\); characters above 0x7f
must be written as \\xNN in the intended codepage.

Usage: python3 vecasm.py file.vec [...]   writes file.bin next to each source
       python3 vecasm.py --check file.vec  exits 1 if file.bin is out of date
"""
import ast
import re
import struct
import sys
from pathlib import Path

TOKEN = re.compile(r'"(?:[^"\\]|\\.)*"|\S+')
INT_FMT = {"u8": "<B", "u16": "<H", "u32": "<I", "i8": "<b", "i16": "<h", "i32": "<i"}


class AsmError(Exception):
    pass


def parse_int(tok: str) -> int:
    try:
        return int(tok, 0)
    except ValueError:
        raise AsmError(f"not an integer: {tok}")


def parse_str(tok: str) -> bytes:
    if not (tok.startswith('"') and tok.endswith('"')):
        raise AsmError(f"expected a quoted string, got {tok}")
    return ast.literal_eval("b" + tok)


DIRECTIVES = set(INT_FMT) | {"raw", "bstr8", "bstr16", "hex", "frame", "}"}


def assemble(text: str) -> bytes:
    out = bytearray()
    frame_start = None  # offset of the current frame's length field

    def emit(op, args):
        nonlocal frame_start
        if op in INT_FMT:
            if not args:
                raise AsmError(f"{op} needs a value")
            for a in args:
                out.extend(struct.pack(INT_FMT[op], parse_int(a)))
        elif op == "raw":
            for a in args:
                out.extend(parse_str(a))
        elif op in ("bstr8", "bstr16"):
            if len(args) != 1:
                raise AsmError(f"{op} takes one string")
            b = parse_str(args[0])
            out.extend(struct.pack("<B" if op == "bstr8" else "<H", len(b)) + b)
        elif op == "hex":
            for a in args:
                if not re.fullmatch(r"[0-9a-fA-F]{2}", a):
                    raise AsmError(f"bad hex byte {a}")
                out.append(int(a, 16))
        elif op == "frame":
            if frame_start is not None:
                raise AsmError("nested frame")
            if len(args) != 2 or args[1] != "{":
                raise AsmError("syntax: frame OPCODE {")
            frame_start = len(out)
            out.extend(b"\0\0\0\0" + struct.pack("<H", parse_int(args[0])))
        elif op == "}":
            if frame_start is None:
                raise AsmError("'}' without frame")
            out[frame_start:frame_start + 4] = struct.pack("<I", len(out) - frame_start - 6)
            frame_start = None
        else:
            raise AsmError(f"unknown directive {op}")

    for lineno, line in enumerate(text.splitlines(), 1):
        groups = []  # several directives may share a line
        for t in TOKEN.findall(line):
            if t.startswith("#"):
                break
            if t in DIRECTIVES or not groups:
                groups.append([t])
            else:
                groups[-1].append(t)
        try:
            for g in groups:
                emit(g[0], g[1:])
        except AsmError as e:
            raise AsmError(f"line {lineno}: {e}") from None
    if frame_start is not None:
        raise AsmError("unterminated frame")
    return bytes(out)


def read_meta(text: str) -> dict:
    first = text.splitlines()[0] if text else ""
    if not first.startswith("#!"):
        raise AsmError("first line must be the '#!' metadata line")
    return dict(kv.split("=", 1) for kv in first[2:].split())


def main(argv):
    check = "--check" in argv
    files = [a for a in argv if a != "--check"]
    stale = 0
    for f in files:
        src = Path(f)
        data = assemble(src.read_text(encoding="ascii"))
        dst = src.with_suffix(".bin")
        if check:
            if not dst.exists() or dst.read_bytes() != data:
                print(f"STALE {dst}")
                stale += 1
        else:
            dst.write_bytes(data)
            print(f"{dst}: {len(data)} bytes")
    return 1 if stale else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
