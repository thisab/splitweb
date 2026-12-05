"""W9XB protocol v0 codec: framing, message schemas, encoder, decoder and a
stream checker. docs/PROTOCOL.md is the source of truth; this module follows it.

Messages are plain dicts: {"op": opcode, <field>: value, ...}. Value types:
  ints -> int; color -> (r, g, b); rect -> (x, y, w, h); strings -> bytes
  (encoded as on the wire); lists -> list; borders -> [(width, style, color)] * 4;
  TEXT -> "text": bytes, "dx": [int]; IMAGE_DATA -> "data": bytes.
"""
import struct

MAGIC = b"W9XB"
VERSION = 0
HEADER_SIZE = 6
MIN_MAX_MESSAGE = 8192
SUPPORTED_CODEPAGES = {874, 1250, 1251, 1252, 1253, 1254, 1255, 1256, 1257, 1258}

PREAMBLE_STATUS = {0: "OK", 1: "VERSION_UNSUPPORTED", 2: "SERVER_BUSY"}
ERROR_CODES = {1: "PROTOCOL_VIOLATION", 2: "MESSAGE_TOO_LARGE", 3: "UNSUPPORTED_CAPABILITY",
               4: "NAVIGATION_FAILED", 5: "LOAD_TIMEOUT", 6: "SERVER_BUSY", 7: "INTERNAL",
               8: "CACHE_OVERFLOW"}
CLIENT_ERROR_CODES = {1, 2, 8}
IMAGE_FORMATS = {1: ("PAL8", 8), 2: ("RGB555", 16), 3: ("BGR24", 24)}
BORDER_STYLES = {0: "none", 1: "solid", 2: "dashed", 3: "dotted"}
LAYER_MODES = {1: "FIXED", 2: "STICKY"}
REGION_KINDS = {1: "LINK", 2: "BUTTON", 3: "TEXT_INPUT", 4: "CHECKBOX", 5: "SELECT"}
REGION_ACTIONS = {1: "REMOTE_CLICK"}
MAX_FONT_IDS = 64
BITMAPINFOHEADER_SIZE = 40
FONT_FLAGS = ["italic", "underline", "strikeout"]
RESERVED_RANGES = [(0x0500, 0x05FF, "patches"), (0x0600, 0x06FF, "form controls"),
                   (0x0700, 0x07FF, "scroll events"), (0x0800, 0x08FF, "local interactions"),
                   (0x0900, 0x09FF, "status/progress"), (0xF000, 0xFFFF, "debug/experimental")]

# opcodes
PING, PONG = 0x0001, 0x0002
HELLO, NAVIGATE, CLICK, RESIZE, BACK, CLIENT_ERROR = 0x0101, 0x0102, 0x0103, 0x0104, 0x0105, 0x0106
HELLO_ACK, BEGIN_DOCUMENT, END_DOCUMENT, ERROR = 0x0201, 0x0202, 0x0203, 0x0204
RECT, TEXT, DRAW_IMAGE, INTERACTIVE_REGION, FIXED_LAYER = 0x0301, 0x0302, 0x0303, 0x0304, 0x0305
DEFINE_FONT, REGISTER_IMAGE, IMAGE_DATA, FREE_IMAGE = 0x0401, 0x0402, 0x0403, 0x0404

OBJ_HEADER = [("object_id", "u32"), ("parent_id", "u32"), ("paint_order", "u32"),
              ("header_flags", "u8"), ("clip", "optclip")]

# opcode -> (name, direction, fields). direction: "c2s", "s2c" or "both".
SCHEMAS = {
    PING: ("PING", "both", [("token", "u32")]),
    PONG: ("PONG", "both", [("token", "u32")]),
    HELLO: ("HELLO", "c2s", [
        ("viewport_w", "u16"), ("viewport_h", "u16"), ("color_depth", "u8"), (None, "res8"),
        ("cache_bytes", "u32"), ("max_message", "u32"), ("codepage", "u16"),
        ("client_name", "bstr8a"), ("fonts", "fontlist"), ("palette", "palette")]),
    NAVIGATE: ("NAVIGATE", "c2s", [("url", "bstr16c")]),
    CLICK: ("CLICK", "c2s", [("revision", "u32"), ("layer_id", "u32"), ("x", "i32"), ("y", "i32"),
                             ("button", "u8"), (None, "res8")]),
    RESIZE: ("RESIZE", "c2s", [("viewport_w", "u16"), ("viewport_h", "u16")]),
    BACK: ("BACK", "c2s", []),
    CLIENT_ERROR: ("CLIENT_ERROR", "c2s", [("code", "u16"), ("fatal", "u8"), (None, "res8"),
                                           ("message", "bstr16a")]),
    HELLO_ACK: ("HELLO_ACK", "s2c", [("session_id", "u32"), ("max_message", "u32"),
                                     ("ping_interval", "u16"), ("server_name", "bstr8a")]),
    BEGIN_DOCUMENT: ("BEGIN_DOCUMENT", "s2c", [
        ("revision", "u32"), ("width", "i32"), ("height", "i32"), ("background", "color"),
        ("flags", "u16"), ("url", "bstr16a"), ("title", "bstr16c")]),
    END_DOCUMENT: ("END_DOCUMENT", "s2c", [("revision", "u32"), ("object_count", "u32"), ("build_ms", "u32")]),
    ERROR: ("ERROR", "s2c", [("code", "u16"), ("fatal", "u8"), (None, "res8"), ("message", "bstr16a")]),
    RECT: ("RECT", "s2c", OBJ_HEADER + [("bounds", "rect"), ("flags", "u8"), ("fill", "color"),
                                        ("borders", "borders")]),
    TEXT: ("TEXT", "s2c", OBJ_HEADER + [("font_id", "u16"), ("color", "color"), ("x", "i32"),
                                        ("baseline", "i32"), ("flags", "u8"), ("text", "textdx")]),
    DRAW_IMAGE: ("DRAW_IMAGE", "s2c", OBJ_HEADER + [("image_id", "u32"), ("dest", "rect")]),
    INTERACTIVE_REGION: ("INTERACTIVE_REGION", "s2c", OBJ_HEADER + [
        ("bounds", "rect"), ("kind", "u8"), ("action", "u8"), ("flags", "u16"),
        ("target_node", "u32"), ("href", "bstr16a")]),
    FIXED_LAYER: ("FIXED_LAYER", "s2c", OBJ_HEADER + [("bounds", "rect"), ("mode", "u8"), (None, "res8"),
                                                      ("sticky_top", "i32"), ("limit_bottom", "i32")]),
    DEFINE_FONT: ("DEFINE_FONT", "s2c", [("font_id", "u16"), ("face", "bstr8c"), ("size", "u16"),
                                         ("weight", "u16"), ("flags", "u8")]),
    REGISTER_IMAGE: ("REGISTER_IMAGE", "s2c", [("image_id", "u32"), ("width", "u16"), ("height", "u16"),
                                               ("format", "u8"), (None, "res8"), ("data_size", "u32")]),
    IMAGE_DATA: ("IMAGE_DATA", "s2c", [("image_id", "u32"), ("offset", "u32"), ("data", "rest")]),
    FREE_IMAGE: ("FREE_IMAGE", "s2c", [("image_id", "u32")]),
}
NAMES = {op: s[0] for op, s in SCHEMAS.items()}
OBJECT_OPS = {RECT, TEXT, DRAW_IMAGE, INTERACTIVE_REGION, FIXED_LAYER}
RESOURCE_OPS = {DEFINE_FONT, REGISTER_IMAGE, IMAGE_DATA, FREE_IMAGE}
INT = {"u8": "<B", "u16": "<H", "u32": "<I", "i16": "<h", "i32": "<i"}


class ProtocolError(Exception):
    pass


def reserved_range(op):
    for lo, hi, what in RESERVED_RANGES:
        if lo <= op <= hi:
            return what
    return None


def image_stride(width, fmt):
    return ((width * IMAGE_FORMATS[fmt][1] + 31) // 32) * 4


def image_cost(width, height, fmt):
    """Bytes the client holds for an image (PROTOCOL.md §7.4): BITMAPINFOHEADER,
    a 256-entry RGBQUAD color table for PAL8, and the DIB rows."""
    return BITMAPINFOHEADER_SIZE + (1024 if fmt == 1 else 0) + image_stride(width, fmt) * height


# ---------------------------------------------------------------- decoding

class Reader:
    def __init__(self, data: bytes):
        self.data, self.pos = data, 0

    def take(self, n):
        if self.pos + n > len(self.data):
            raise ProtocolError(f"payload too short: need {n} bytes at offset {self.pos}, have {len(self.data) - self.pos}")
        b = self.data[self.pos:self.pos + n]
        self.pos += n
        return b

    def int(self, t):
        return struct.unpack(INT[t], self.take(struct.calcsize(INT[t])))[0]

    def color(self, problems):
        r, g, b, res = self.take(4)
        if res:
            problems.append("color reserved byte is not 0")
        return (r, g, b)

    def rect(self):
        return struct.unpack("<iiii", self.take(16))


def decode_payload(op: int, payload: bytes):
    """Decode one frame payload. Returns (msg, problems)."""
    name, _, fields = SCHEMAS[op]
    r = Reader(payload)
    msg, problems = {"op": op}, []
    for fname, ftype in fields:
        if ftype in INT:
            msg[fname] = r.int(ftype)
        elif ftype == "res8":
            if r.int("u8"):
                problems.append("reserved byte is not 0")
        elif ftype == "color":
            msg[fname] = r.color(problems)
        elif ftype == "rect":
            msg[fname] = r.rect()
        elif ftype in ("bstr8a", "bstr8c"):
            msg[fname] = r.take(r.int("u8"))
        elif ftype in ("bstr16a", "bstr16c"):
            msg[fname] = r.take(r.int("u16"))
        elif ftype == "fontlist":
            msg[fname] = [r.take(r.int("u8")) for _ in range(r.int("u16"))]
        elif ftype == "palette":
            msg[fname] = [tuple(r.take(3)) for _ in range(r.int("u16"))]
        elif ftype == "optclip":
            msg[fname] = r.rect() if msg["header_flags"] & 1 else None
        elif ftype == "borders":
            msg[fname] = [(r.int("u8"), r.int("u8"), r.color(problems)) for _ in range(4)]
        elif ftype == "textdx":
            n = r.int("u16")
            msg["text"] = r.take(n)
            msg["dx"] = [r.int("u16" if msg["flags"] & 1 else "u8") for _ in range(n)]
        elif ftype == "rest":
            msg[fname] = r.take(len(payload) - r.pos)
        else:
            raise AssertionError(ftype)
    if r.pos != len(payload):
        problems.append(f"{len(payload) - r.pos} trailing bytes in payload")
    return msg, problems


# ---------------------------------------------------------------- encoding

def encode_payload(msg: dict) -> bytes:
    op = msg["op"]
    out = bytearray()
    for fname, ftype in SCHEMAS[op][2]:
        v = msg.get(fname)
        if ftype in INT:
            out += struct.pack(INT[ftype], v)
        elif ftype == "res8":
            out.append(0)
        elif ftype == "color":
            out += bytes(v) + b"\0"
        elif ftype == "rect":
            out += struct.pack("<iiii", *v)
        elif ftype in ("bstr8a", "bstr8c"):
            out += struct.pack("<B", len(v)) + v
        elif ftype in ("bstr16a", "bstr16c"):
            out += struct.pack("<H", len(v)) + v
        elif ftype == "fontlist":
            out += struct.pack("<H", len(v))
            for f in v:
                out += struct.pack("<B", len(f)) + f
        elif ftype == "palette":
            out += struct.pack("<H", len(v))
            for rgb in v:
                out += bytes(rgb)
        elif ftype == "optclip":
            if msg["header_flags"] & 1:
                out += struct.pack("<iiii", *v)
        elif ftype == "borders":
            for w, s, c in v:
                out += bytes((w, s)) + bytes(c) + b"\0"
        elif ftype == "textdx":
            text, dx = msg["text"], msg["dx"]
            if len(dx) != len(text):
                raise ValueError("dx must have one entry per character")
            out += struct.pack("<H", len(text)) + text
            fmt = "<H" if msg["flags"] & 1 else "<B"
            for d in dx:
                out += struct.pack(fmt, d)
        elif ftype == "rest":
            out += v
    return bytes(out)


def encode_frame(msg: dict) -> bytes:
    payload = encode_payload(msg)
    return struct.pack("<IH", len(payload), msg["op"]) + payload


def client_preamble(version=VERSION) -> bytes:
    return MAGIC + struct.pack("<HH", version, 0)


def server_preamble(status=0, version=VERSION, reason=b"") -> bytes:
    out = MAGIC + struct.pack("<HH", version, status)
    if status:
        out += struct.pack("<H", len(reason)) + reason
    return out


# ---------------------------------------------------------------- stream decoding + checks

class Frame:
    def __init__(self, offset, op, length, msg=None, problems=None, skipped=None):
        self.offset, self.op, self.length = offset, op, length
        self.msg, self.problems, self.skipped = msg, problems or [], skipped


class StreamChecker:
    """Applies the ordering and consistency rules of PROTOCOL.md to decoded frames."""

    def __init__(self, direction, preamble, cache_bytes=None):
        self.direction = direction
        self.expect_hello = preamble
        self.cache_bytes = cache_bytes
        self.closed = False
        self.doc = None              # state of the document being received
        self.last_revision = None
        self.images = {}             # image_id -> {"size", "received", "cost"}
        self.fonts = set()           # font ids are scoped to the session

    def check(self, f: Frame):
        p = f.problems
        m, op = f.msg, f.op
        if self.closed:
            p.append("frame after a fatal ERROR (the connection should be closed)")
        want = HELLO if self.direction == "c2s" else HELLO_ACK
        if self.expect_hello:
            if op != want:
                p.append(f"first frame must be {NAMES[want]}")
            self.expect_hello = False
        elif op == want:
            p.append(f"{NAMES[want]} after the handshake")
        getattr(self, "on_" + NAMES[op].lower(), lambda m, p: None)(m, p)
        if op in OBJECT_OPS:
            self.on_object(m, p)
        if (op in OBJECT_OPS or op in RESOURCE_OPS) and op != FREE_IMAGE and self.doc is None:
            p.append("object or resource outside a document")

    # session
    def on_hello(self, m, p):
        if not 160 <= m["viewport_w"] <= 4096 or not 120 <= m["viewport_h"] <= 4096:
            p.append("viewport out of range")
        if m["color_depth"] not in (8, 16, 24):
            p.append("color_depth must be 8, 16 or 24")
        want = 256 if m["color_depth"] == 8 else 0
        if len(m["palette"]) != want:
            p.append(f"palette must have {want} entries for color_depth {m['color_depth']}")
        if m["max_message"] < MIN_MAX_MESSAGE:
            p.append(f"max_message below {MIN_MAX_MESSAGE}")
        if m["codepage"] not in SUPPORTED_CODEPAGES:
            p.append(f"codepage {m['codepage']} not supported in v0")
        self.cache_bytes = m["cache_bytes"]

    def on_click(self, m, p):
        if m["button"] != 0:
            p.append("button must be 0 (left) in v0")

    def on_client_error(self, m, p):
        if m["code"] not in CLIENT_ERROR_CODES:
            p.append(f"code {m['code']} is not a client error code")
        if m["fatal"] not in (0, 1):
            p.append("fatal must be 0 or 1")
        elif m["code"] in (1, 2) and not m["fatal"]:
            p.append("PROTOCOL_VIOLATION and MESSAGE_TOO_LARGE are fatal")
        elif m["code"] == 8 and m["fatal"]:
            p.append("CACHE_OVERFLOW is not fatal")
        if m["fatal"]:
            self.closed = True

    def on_error(self, m, p):
        if m["code"] not in ERROR_CODES or m["code"] == 8:
            p.append(f"unknown error code {m['code']}")
        if m["fatal"] not in (0, 1):
            p.append("fatal must be 0 or 1")
        if self.doc is not None and not m["fatal"]:
            p.append("non-fatal ERROR inside a document")
        if m["fatal"]:
            self.closed = True

    # documents
    def on_begin_document(self, m, p):
        if self.doc is not None:
            p.append("BEGIN_DOCUMENT inside a document")
        if self.last_revision is not None and m["revision"] <= self.last_revision:
            p.append(f"revision {m['revision']} does not increase (previous {self.last_revision})")
        if m["flags"] & ~1:
            p.append("undefined BEGIN_DOCUMENT flags set")
        if m["width"] < 0 or m["height"] < 0:
            p.append("negative document size")
        self.last_revision = m["revision"]
        self.doc = {"revision": m["revision"], "objects": 0, "ids": set(), "layers": set(),
                    "order": None}

    def on_end_document(self, m, p):
        d = self.doc
        if d is None:
            p.append("END_DOCUMENT without BEGIN_DOCUMENT")
            return
        if m["revision"] != d["revision"]:
            p.append(f"revision {m['revision']} does not match BEGIN_DOCUMENT {d['revision']}")
        if m["object_count"] != d["objects"]:
            p.append(f"object_count {m['object_count']} but {d['objects']} objects were sent")
        self.doc = None

    def on_define_font(self, m, p):
        if self.doc is None:
            return
        if not 1 <= m["font_id"] <= MAX_FONT_IDS:
            p.append(f"font_id {m['font_id']} outside 1-{MAX_FONT_IDS}")
        if m["font_id"] in self.fonts:
            p.append(f"font_id {m['font_id']} defined twice in this session")
        if not 100 <= m["weight"] <= 900:
            p.append("weight out of range 100-900")
        if m["flags"] & ~7:
            p.append("undefined font flags set")
        self.fonts.add(m["font_id"])

    def on_register_image(self, m, p):
        i = m["image_id"]
        if i == 0:
            p.append("image_id 0 is invalid")
        if i in self.images:
            p.append(f"image {i} registered twice without FREE_IMAGE")
        if m["format"] not in IMAGE_FORMATS:
            p.append(f"unknown image format {m['format']}")
        elif m["data_size"] != image_stride(m["width"], m["format"]) * m["height"]:
            p.append(f"data_size {m['data_size']} != stride*height "
                     f"{image_stride(m['width'], m['format']) * m['height']}")
        cost = image_cost(m["width"], m["height"], m["format"]) if m["format"] in IMAGE_FORMATS else 0
        self.images[i] = {"size": m["data_size"], "received": 0, "cost": cost}
        if self.cache_bytes is not None:
            used = sum(v["cost"] for v in self.images.values())
            if used > self.cache_bytes:
                p.append(f"image cache over limit: {used} > {self.cache_bytes} bytes")

    def on_image_data(self, m, p):
        im = self.images.get(m["image_id"])
        if im is None:
            p.append(f"IMAGE_DATA for unregistered image {m['image_id']}")
            return
        if m["offset"] != im["received"]:
            p.append(f"chunk offset {m['offset']}, expected {im['received']}")
        im["received"] = m["offset"] + len(m["data"])
        if im["received"] > im["size"]:
            p.append(f"image data exceeds data_size ({im['received']} > {im['size']})")

    def on_free_image(self, m, p):
        if self.images.pop(m["image_id"], None) is None:
            p.append(f"FREE_IMAGE for unknown image {m['image_id']}")

    def on_object(self, m, p):
        d = self.doc
        if d is None:
            return
        d["objects"] += 1
        oid = m["object_id"]
        if oid == 0:
            p.append("object_id 0 is invalid")
        if oid in d["ids"]:
            p.append(f"object_id {oid} used twice")
        d["ids"].add(oid)
        if m["parent_id"] != 0 and m["parent_id"] not in d["layers"]:
            p.append(f"parent_id {m['parent_id']} is not a FIXED_LAYER sent earlier")
        if m["header_flags"] & ~1:
            p.append("undefined header_flags set")
        if d["order"] is not None and m["paint_order"] < d["order"]:
            p.append(f"paint_order {m['paint_order']} < previous {d['order']}")
        d["order"] = m["paint_order"]
        for k in ("clip", "bounds", "dest"):
            r = m.get(k)
            if r is not None and (r[2] < 0 or r[3] < 0):
                p.append(f"{k} has negative size")
        op = m["op"]
        if op == TEXT:
            if m["font_id"] not in self.fonts:
                p.append(f"font_id {m['font_id']} not defined in this session")
            if m["flags"] & 1 and all(x <= 255 for x in m["dx"]):
                p.append("DX_U16 used although every advance fits in u8")
            if m["flags"] & ~1:
                p.append("undefined TEXT flags set")
        elif op == RECT:
            if m["flags"] & ~1:
                p.append("undefined RECT flags set")
            if any(s not in BORDER_STYLES for _, s, _ in m["borders"]):
                p.append("unknown border style")
        elif op == DRAW_IMAGE:
            im = self.images.get(m["image_id"])
            if im is None:
                p.append(f"image {m['image_id']} not registered")
            elif im["received"] != im["size"]:
                p.append(f"image {m['image_id']} drawn before all its data arrived")
        elif op == INTERACTIVE_REGION:
            if m["kind"] not in REGION_KINDS:
                p.append(f"region kind {m['kind']} is {'invalid' if m['kind'] == 0 else 'reserved'}")
            if m["action"] not in REGION_ACTIONS:
                p.append(f"region action {m['action']} is {'invalid' if m['action'] == 0 else 'reserved'}")
            if m["flags"]:
                p.append("region flags must be 0 in v0")
            if m["kind"] != 1 and m["href"]:
                p.append("href is only for LINK regions")
            if len(m["href"]) > 1024:
                p.append("href longer than 1024 bytes")
        elif op == FIXED_LAYER:
            if m["parent_id"] != 0:
                p.append("FIXED_LAYER must have parent_id 0")
            if m["mode"] not in LAYER_MODES:
                p.append(f"unknown layer mode {m['mode']}")
            elif m["mode"] == 1 and (m["sticky_top"] or m["limit_bottom"]):
                p.append("FIXED layer must have sticky_top = limit_bottom = 0")
            d["layers"].add(oid)

    def finish(self):
        out = []
        if self.doc is not None:
            out.append("stream ends inside a document")
        return out


def decode_stream(data: bytes, direction: str, preamble: bool, max_message: int, cache_bytes=None):
    """Decode a byte stream as received by one side. Returns (preamble_info, frames, problems)."""
    pos, pre, problems = 0, None, []
    checker = StreamChecker(direction, preamble, cache_bytes)
    if preamble:
        if len(data) < 8:
            return None, [], ["truncated preamble"]
        magic, ver, word = data[:4], *struct.unpack("<HH", data[4:8])
        pos = 8
        pre = {"magic": magic, "version": ver}
        if magic != MAGIC:
            problems.append("bad magic: not a W9XB peer")
            return pre, [], problems
        if direction == "c2s":
            pre["reserved"] = word
            if word:
                problems.append("preamble reserved field is not 0")
        else:
            pre["status"] = word
            if word:
                if len(data) < pos + 2:
                    return pre, [], problems + ["truncated refusal reason"]
                n = struct.unpack("<H", data[pos:pos + 2])[0]
                pre["reason"] = data[pos + 2:pos + 2 + n]
                pos += 2 + n
                if pos < len(data):
                    problems.append(f"{len(data) - pos} bytes after a refused preamble")
                return pre, [], problems
    frames = []
    while pos < len(data):
        if len(data) - pos < HEADER_SIZE:
            problems.append(f"truncated frame header at offset {pos}")
            break
        length, op = struct.unpack("<IH", data[pos:pos + 6])
        if HEADER_SIZE + length > max_message:
            problems.append(f"frame at offset {pos} is {HEADER_SIZE + length} bytes, above max_message "
                            f"{max_message}: MESSAGE_TOO_LARGE, connection closed")
            break
        if len(data) - pos - HEADER_SIZE < length:
            problems.append(f"truncated frame at offset {pos}")
            break
        payload = data[pos + 6:pos + 6 + length]
        f = Frame(pos, op, length)
        if op not in SCHEMAS:
            rr = reserved_range(op)
            f.skipped = f"reserved: {rr}" if rr else "unknown opcode"
            if rr:
                f.problems.append("opcode in a reserved range must not be sent in v0")
        else:
            want = SCHEMAS[op][1]
            try:
                f.msg, f.problems = decode_payload(op, payload)
            except ProtocolError as e:
                f.problems.append(str(e))
            if want not in ("both", direction):
                f.problems.append(f"{NAMES[op]} is not valid in direction {direction}")
            elif f.msg is not None:
                checker.check(f)
        frames.append(f)
        pos += HEADER_SIZE + length
    problems += checker.finish()
    return pre, frames, problems


# ---------------------------------------------------------------- canonical description

def q(b: bytes, codepage=None) -> str:
    r"""Quote a wire string in the canonical form: cp strings are decoded with the
    codepage, ascii strings must be 7-bit. Backslash, double quote and anything that
    is not printable are escaped as \\, \" and \xNN (code point, for cp strings)."""
    s = b.decode(f"cp{codepage}", errors="replace") if codepage is not None else b.decode("latin-1")
    out = []
    for ch in s:
        c = ord(ch)
        if ch in '\\"':
            out.append("\\" + ch)
        elif c < 0x20 or c == 0x7F or (codepage is None and c > 0x7F):
            out.append(f"\\x{c:02x}")
        else:
            out.append(ch)
    return '"' + "".join(out) + '"'


def fmt_color(c):
    return "#%02x%02x%02x" % c


def fmt_rect(r):
    return "x=%d y=%d w=%d h=%d" % r


def describe_fields(m: dict, codepage: int):
    op = m["op"]
    lines = []

    def add(k, v):
        lines.append(f"  {k}: {v}")

    for fname, ftype in SCHEMAS[op][2]:
        if fname is None or fname == "header_flags":
            continue
        v = m.get(fname)
        if op == RECT and fname == "flags":
            continue
        if op == TEXT and fname == "flags":
            continue
        if ftype in ("bstr8a", "bstr16a"):
            add(fname, q(v))
        elif ftype in ("bstr8c", "bstr16c"):
            add(fname, q(v, codepage))
        elif ftype == "fontlist":
            add(fname, "[" + ", ".join(q(f, codepage) for f in v) + "]")
        elif ftype == "palette":
            rgb = lambda t: "(%d,%d,%d)" % t
            add(fname, "none" if not v else f"{len(v)} entries, [0]={rgb(v[0])} [{len(v) - 1}]={rgb(v[-1])}")
        elif ftype == "optclip":
            add("clip", "none" if v is None else fmt_rect(v))
        elif ftype == "color":
            if op == RECT and fname == "fill":
                add("fill", fmt_color(v) if m["flags"] & 1 else "none")
            else:
                add(fname, fmt_color(v))
        elif ftype == "rect":
            add(fname, fmt_rect(v))
        elif ftype == "borders":
            for side, (w, s, c) in zip(("top", "right", "bottom", "left"), v):
                add(f"border_{side}", "none" if w == 0 or s == 0 else
                    f"{w} {BORDER_STYLES.get(s, f'style{s}')} {fmt_color(c)}")
        elif ftype == "textdx":
            add("text", q(m["text"], codepage))
            add("dx", ("u16 " if m["flags"] & 1 else "u8 ") + "[" + ", ".join(map(str, m["dx"])) + "]")
        elif ftype == "rest":
            hx = " ".join(f"{b:02x}" for b in v[:16]) + (" ..." if len(v) > 16 else "")
            add(fname, f"{len(v)} bytes: {hx}" if v else "0 bytes")
        elif op in (ERROR, CLIENT_ERROR) and fname == "code":
            add(fname, f"{ERROR_CODES.get(v, 'UNKNOWN')} ({v})")
        elif op in (ERROR, CLIENT_ERROR) and fname == "fatal":
            add(fname, "yes" if v else "no")
        elif op == REGISTER_IMAGE and fname == "format":
            add(fname, IMAGE_FORMATS.get(v, (f"UNKNOWN({v})",))[0])
        elif op == INTERACTIVE_REGION and fname == "kind":
            add(fname, REGION_KINDS.get(v, f"RESERVED({v})" if v else "INVALID(0)"))
        elif op == INTERACTIVE_REGION and fname == "action":
            add(fname, REGION_ACTIONS.get(v, f"RESERVED({v})" if v else "INVALID(0)"))
        elif op == FIXED_LAYER and fname == "mode":
            add(fname, LAYER_MODES.get(v, f"UNKNOWN({v})"))
        elif op == DEFINE_FONT and fname == "flags":
            add(fname, "[" + ", ".join(n for i, n in enumerate(FONT_FLAGS) if v >> i & 1) + "]")
        elif op == BEGIN_DOCUMENT and fname == "flags":
            add(fname, "[WIDTH_CLAMPED]" if v & 1 else "[]")
        elif op == CLICK and fname == "button":
            add(fname, "left" if v == 0 else str(v))
        else:
            add(fname, str(v))
    return lines


def describe_stream(data: bytes, direction: str, preamble: bool, max_message: int,
                    codepage: int = 1252, cache_bytes=None) -> str:
    pre, frames, problems = decode_stream(data, direction, preamble, max_message, cache_bytes)
    out = [f"stream {direction}, {len(data)} bytes"]
    nprob = len(problems)
    if pre is not None:
        line = f"PREAMBLE magic={q(pre['magic'])} version={pre['version']}"
        if "status" in pre:
            line += f" status={PREAMBLE_STATUS.get(pre['status'], pre['status'])}"
        out.append(line)
        if "reason" in pre:
            out.append(f"  reason: {q(pre['reason'])}")
    for i, f in enumerate(frames, 1):
        name = NAMES.get(f.op, "UNKNOWN")
        out.append(f"#{i} {name} op=0x{f.op:04x} len={f.length}")
        if f.skipped:
            out.append(f"  skipped ({f.skipped})")
        if f.msg is not None:
            if f.op == HELLO:
                codepage = f.msg["codepage"]
            out += describe_fields(f.msg, codepage)
        for pr in f.problems:
            out.append(f"  !! {pr}")
        nprob += len(f.problems)
    for pr in problems:
        out.append(f"!! {pr}")
    out.append(f"-- {len(frames)} frames, {nprob} problems")
    return "\n".join(out) + "\n"
