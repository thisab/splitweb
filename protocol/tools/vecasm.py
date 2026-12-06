"""Assembler for protocol test vectors (.vec -> .bin).

Knows only primitive encodings, not message meanings, so that the vectors are an
independent check of the decoder. Syntax: directives separated by whitespace, several per line allowed ('#'
starts a comment outside strings):

    #! direction=s2c preamble=yes max_message=65536   (metadata, first line)
    u8 1 2 3          u16 / u32 / u64 / i8 / i16 / i32 likewise (little-endian); hex or decimal
    fx 12.5 -0.25     26.6 fixed point as i32 (value x 64, must be exact)
    ufx 7.015625      26.6 fixed point as u16
    fill16 253 0xffff N copies of a u16 value (fill8 likewise for bytes)
    raw "SPWB"        bytes of the string, no length prefix
    bstr8 "text"      u8 length + bytes      bstr16 "text"   u16 length + bytes
    hex 00 ff 7a      literal bytes
    frame 0x0201 {    starts a frame: u32 payload length (computed) + u16 opcode
    }                 ends the frame

Strings use Python bytes-literal escapes (\\xNN, \\", \\\\); characters above 0x7f
must be written as \\xNN bytes in the intended charset.

Usage: python3 vecasm.py file.vec [...]   writes file.bin next to each source
       python3 vecasm.py --check file.vec  exits 1 if file.bin is out of date
       python3 vecasm.py --list file.vec   prints the offset, opcode and payload length
                                           of every frame (to write expected .txt files)
"""
import ast
from fractions import Fraction
import re
import struct
import sys
from pathlib import Path

TOKEN = re.compile(r'"(?:[^"\\]|\\.)*"|\S+')
INT_FMT = {"u8": "<B", "u16": "<H", "u32": "<I", "u64": "<Q", "i8": "<b", "i16": "<h", "i32": "<i"}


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


DIRECTIVES = set(INT_FMT) | {"fx", "ufx", "fill8", "fill16", "raw", "bstr8", "bstr16", "hex",
                             "frame", "}"}


def parse_fx(tok: str) -> int:
    try:
        v = Fraction(tok) * 64
    except ValueError:
        raise AsmError(f"not a number: {tok}")
    if v.denominator != 1:
        raise AsmError(f"{tok} is not a multiple of 1/64")
    return int(v)


def assemble(text: str, frames=None) -> bytes:
    """Assemble a source. If frames is a list, (offset, opcode, payload length) of each
    frame is appended to it."""
    out = bytearray()
    frame_start = None  # offset of the current frame's length field

    def emit(op, args):
        nonlocal frame_start
        if op in INT_FMT:
            if not args:
                raise AsmError(f"{op} needs a value")
            for a in args:
                out.extend(struct.pack(INT_FMT[op], parse_int(a)))
        elif op in ("fx", "ufx"):
            if not args:
                raise AsmError(f"{op} needs a value")
            for a in args:
                try:
                    out.extend(struct.pack("<i" if op == "fx" else "<H", parse_fx(a)))
                except struct.error:
                    raise AsmError(f"{a} out of range for {op}")
        elif op in ("fill8", "fill16"):
            if len(args) != 2:
                raise AsmError(f"syntax: {op} COUNT VALUE")
            out.extend(struct.pack("<B" if op == "fill8" else "<H", parse_int(args[1])) * parse_int(args[0]))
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
            length = len(out) - frame_start - 6
            out[frame_start:frame_start + 4] = struct.pack("<I", length)
            if frames is not None:
                frames.append((frame_start, struct.unpack("<H", out[frame_start + 4:frame_start + 6])[0], length))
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
    check, listing = "--check" in argv, "--list" in argv
    files = [a for a in argv if not a.startswith("--")]
    stale = 0
    for f in files:
        src = Path(f)
        frames = []
        data = assemble(src.read_text(encoding="ascii"), frames)
        if listing:
            print(f"{src}: {len(data)} bytes")
            for i, (off, opc, n) in enumerate(frames, 1):
                print(f"  #{i} offset={off} op=0x{opc:04x} len={n}")
            continue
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
