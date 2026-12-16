"""Splitweb protocol 0.5 codec: framing, message schemas, TLV capabilities, encoder,
decoder, a stream checker and the canonical description used by the test vectors.
docs/PROTOCOL.md is the source of truth; section numbers below refer to it.

Messages are plain dicts: {"op": opcode, <field>: value, ...}. Value types:
  integers and fx values -> int (fx in 1/64 px units); color -> (r, g, b);
  fxrect -> (x, y, w, h) in fx units; strings -> bytes as on the wire;
  TEXT -> "char_count", "text": bytes, "advances": [int] or None (IMPLICIT);
  borders -> [(width_fx, style, (r, g, b))] * 4; IMAGE_DATA -> "data": bytes;
  TLV lists -> [{"type": t, "raw": bytes}] (the value as sent).
"""
import codecs
import struct

from . import images as IMG

MAGIC = b"SPWB"
VERSION = (0, 5)
HEADER_SIZE = 6
MIN_MAX_MESSAGE = 8192
MAX_FONT_IDS = 64
OPTIONAL_BIT = 0x8000
PLATFORM_OPS = 0xF000    # 0xF000-0xFFFF: platform-specific and experimental, skipped if unknown

PREAMBLE_STATUS = {0: "OK", 1: "VERSION_UNSUPPORTED", 2: "SERVER_BUSY"}

# §3.1 charsets: id -> (name, python codec or None for utf-8, undefined bytes)
CHARSETS = {
    1: ("windows-1252", "cp1252", {0x81, 0x8D, 0x8F, 0x90, 0x9D}),
    2: ("cp437", "cp437", set()),
    3: ("cp850", "cp850", set()),
    4: ("iso-8859-1", "latin-1", set()),
    5: ("iso-8859-15", "iso8859_15", set()),
    6: ("utf-8", None, set()),
}
UTF8 = 6

# §4.1 pixel formats: id -> (name, bits per pixel, kind). Kind "pixel" (defined),
# "reserved", or "coverage" (mask resources of §9.9).
PIXEL_FORMATS = {1: ("PAL8", 8, "pixel"), 2: ("RGB555", 16, "pixel"), 3: ("RGB565", 16, "pixel"),
                 4: ("RGB888", 24, "pixel"), 5: ("MONO1", 1, "reserved"), 6: ("GRAY8", 8, "reserved"),
                 7: ("RGBA8888", 32, "reserved"), 8: ("MASK1", 1, "coverage"),
                 9: ("MASK2", 2, "coverage")}
PAL8, RGB555, RGB565, RGB888, MASK1, MASK2 = 1, 2, 3, 4, 8, 9

# §5.9 features
# (6 is reserved: formerly NAVIGATION_CONTROLS)
FEATURES = {1: "SEMANTIC_TEXT", 2: "STICKY_LAYERS", 3: "IMAGE_STRETCH", 4: "IMPLICIT_ADVANCES",
            5: "DEGRADED_TEXT", 7: "DOWNLOADS", 8: "SCROLL_POSITION", 9: "MASKS", 10: "MASKS_2BPP",
            11: "IMAGE_DEFLATE", 12: "IMAGE_JPEG", 13: "INTERACTION"}
F_SEMANTIC, F_STICKY, F_STRETCH, F_IMPLICIT, F_DEGRADED, F_DOWNLOADS = 1, 2, 3, 4, 5, 7
F_SCROLL, F_MASKS, F_MASKS_2BPP, F_DEFLATE, F_JPEG, F_INTERACTION = 8, 9, 10, 11, 12, 13
FEATURE_REQUIRES = {F_MASKS_2BPP: F_MASKS, F_INTERACTION: F_SCROLL}
# §9.9.2: the feature a coverage format needs
MASK_FEATURE = {MASK1: F_MASKS, MASK2: F_MASKS_2BPP}
# §4.4: the feature a codec needs (RAW needs none)
CODEC_FEATURE = {IMG.DEFLATE: F_DEFLATE, IMG.JPEG: F_JPEG}
# §9.10.1 placeholder reasons, with the text a client draws (§9.10.2)
PLACEHOLDER_REASONS = {1: ("TOO_LARGE", "Image too large"), 2: ("CACHE_FULL", "Image cache full"),
                       3: ("UNAVAILABLE", "Image unavailable"),
                       4: ("DECODING_FAILED", "Image decoding failed")}

# §10.8 downloads
DL_SIZE_KNOWN = 1
DL_STATUS = {0: "COMPLETE", 1: "CANCELLED", 2: "FAILED", 3: "TOO_LARGE"}
DL_REASONS = {1: "REJECTED", 2: "USER", 3: "WRITE_FAILED", 4: "TOO_LARGE", 5: "OTHER"}
DL_FILENAME_MAX, DL_URL_MAX, DL_MESSAGE_MAX = 255, 1024, 256
U32_MAX, U64_MAX = 0xFFFFFFFF, 0xFFFFFFFFFFFFFFFF

# §10.6 error codes: code -> (name, sent by, fatal)
ERROR_CODES = {1: ("PROTOCOL_VIOLATION", "both", True), 2: ("MESSAGE_TOO_LARGE", "both", True),
               3: ("UNSUPPORTED_CAPABILITY", "s2c", True), 4: ("NAVIGATION_FAILED", "s2c", False),
               5: ("LOAD_TIMEOUT", "s2c", False), 6: ("SERVER_BUSY", "s2c", True),
               7: ("INTERNAL", "s2c", False), 8: ("CACHE_OVERFLOW", "c2s", False),
               9: ("UNSUPPORTED_MESSAGE", "both", True), 10: ("DOCUMENT_OVERFLOW", "c2s", False),
               11: ("OUT_OF_MEMORY", "c2s", False), 12: ("DECODE_FAILED", "c2s", False),
               13: ("DECODE_NO_MEMORY", "c2s", False)}

BORDER_STYLES = {0: "none", 1: "solid", 2: "dashed", 3: "dotted"}
LAYER_MODES = {1: "FIXED", 2: "STICKY"}
REGION_KINDS = {1: "LINK", 2: "BUTTON", 3: "TEXT_INPUT", 4: "CHECKBOX", 5: "SELECT"}
REGION_ACTIONS = {1: "REMOTE_CLICK", 2: "TEXT_ENTRY"}
# §9.5 per kind: the action it takes and its flag names (bit order)
LINK, BUTTON, TEXT_INPUT, CHECKBOX, SELECT = 1, 2, 3, 4, 5
REMOTE_CLICK, TEXT_ENTRY = 1, 2
REGION_ACTION_OF = {LINK: REMOTE_CLICK, BUTTON: REMOTE_CLICK, TEXT_INPUT: TEXT_ENTRY,
                    CHECKBOX: REMOTE_CLICK, SELECT: REMOTE_CLICK}
REGION_FLAGS = {LINK: [], BUTTON: ["SUBMIT"], TEXT_INPUT: ["MULTILINE", "PASSWORD", "TRUNCATED", "LOSSY"],
                CHECKBOX: ["CHECKED", "RADIO"], SELECT: []}
RF_MULTILINE, RF_PASSWORD, RF_TRUNCATED, RF_LOSSY = 1, 2, 4, 8
RF_SUBMIT, RF_CHECKED, RF_RADIO = 1, 1, 2
REGION_TEXT_MAX = 1024
REGION_VALUES_MAX = 16384     # TEXT_INPUT values per document
DOC_SAME_PAGE = 4
DOC_FLAGS = ["WIDTH_CLAMPED", "TRUNCATED", "SAME_PAGE"]
# §10.10, §10.11
INPUT_SUBMIT = 1
INPUT_TEXT_MAX = 1024
OUTCOMES = {0: "NO_CHANGE", 1: "REFRESHED", 2: "NAVIGATED", 3: "STALE", 4: "REFUSED", 5: "SUPERSEDED",
            6: "FAILED"}
NO_CHANGE, REFRESHED, NAVIGATED, STALE, REFUSED, SUPERSEDED, FAILED = range(7)
RESULT_NOT_SUBMITTED = 1
TEXT_FLAGS = ["IMPLICIT", "WIDE"]
DECORATION = ["underline", "strikeout"]
FONT_STYLE = ["bold", "italic"]
OBJECT_COST = 32

# §7.2 reserved opcode ranges (critical numbering; optional ones are the same | 0x8000)
RESERVED_OPS = [(0x0500, 0x05FF, "patches"), (0x0600, 0x06FF, "form controls"),
                (0x0700, 0x07FF, "scroll events"), (0x0800, 0x08FF, "local interactions"),
                (0x0900, 0x09FF, "status")]

# opcodes
PING, PONG = 0x0001, 0x0002
HELLO, NAVIGATE, CLICK, RESIZE, BACK, CLIENT_ERROR = 0x0101, 0x0102, 0x0103, 0x0104, 0x0105, 0x0106
HELLO_ACK, BEGIN_DOCUMENT, END_DOCUMENT, ERROR = 0x0201, 0x0202, 0x0203, 0x0204
RECT, TEXT, DRAW_IMAGE, INTERACTIVE_REGION, LAYER = 0x0301, 0x0302, 0x0303, 0x0304, 0x0305
DEFINE_FONT, REGISTER_IMAGE, IMAGE_DATA, FREE_IMAGE = 0x0401, 0x0402, 0x0403, 0x0404
SEMANTIC_TEXT = 0x8301
FORWARD, RELOAD, STOP = 0x0107, 0x0108, 0x0109
DOWNLOAD_ACCEPT, DOWNLOAD_CREDIT, DOWNLOAD_CANCEL = 0x010A, 0x010B, 0x010C
DOWNLOAD_OFFER, DOWNLOAD_DATA, DOWNLOAD_END = 0x0205, 0x0206, 0x0207
INPUT_TEXT, INTERACTION_RESULT = 0x010D, 0x0209
SCROLL_TO, DRAW_MASK, IMAGE_PLACEHOLDER = 0x0208, 0x0306, 0x0307
# Messages of features specified but not implemented here: defined, so not
# UNSUPPORTED_MESSAGE, but never valid, since their feature is never enabled. None in 0.3.
UNIMPLEMENTED_OPS = {}
# §10.9 scroll position
SCROLL_REASONS = {0: "INITIAL", 1: "FRAGMENT", 2: "RESTORE"}
SCROLL_URL_ONLY = 1
SCROLL_URL_MAX = 1024

OBJ_HEADER = [("object_id", "u32"), ("parent_id", "u32"), ("paint_order", "u32"),
              ("header_flags", "u8"), ("clip", "optclip")]
ERROR_FIELDS = [("code", "u16"), ("fatal", "u8"), (None, "res8"), ("subject", "u32"),
                ("message", "bstr16a")]

# opcode -> (name, direction, fields). direction: "c2s", "s2c" or "both".
SCHEMAS = {
    PING: ("PING", "both", [("token", "u32")]),
    PONG: ("PONG", "both", [("token", "u32")]),
    HELLO: ("HELLO", "c2s", [("tlvs", "tlvs")]),
    NAVIGATE: ("NAVIGATE", "c2s", [("url", "bstr16c")]),
    CLICK: ("CLICK", "c2s", [("revision", "u32"), ("layer_id", "u32"), ("x", "fx"), ("y", "fx"),
                             ("button", "u8"), ("flags", "u8"), ("seq", "u32"), ("target_node", "u32"),
                             ("scroll_x", "fx"), ("scroll_y", "fx")]),
    INPUT_TEXT: ("INPUT_TEXT", "c2s", [("revision", "u32"), ("seq", "u32"), ("target_node", "u32"),
                                       ("flags", "u8"), (None, "res8"), ("text", "bstr16c")]),
    INTERACTION_RESULT: ("INTERACTION_RESULT", "s2c", [("seq", "u32"), ("outcome", "u8"), ("flags", "u8"),
                                                       ("revision", "u32")]),
    RESIZE: ("RESIZE", "c2s", [("width", "u16"), ("height", "u16")]),
    BACK: ("BACK", "c2s", []),
    CLIENT_ERROR: ("CLIENT_ERROR", "c2s", ERROR_FIELDS),
    HELLO_ACK: ("HELLO_ACK", "s2c", [
        ("session_id", "u32"), ("max_message", "u32"), ("ping_interval", "u16"),
        ("charset", "u16"), ("pixel_format", "u8"), (None, "res8"), ("tlvs", "tlvs")]),
    BEGIN_DOCUMENT: ("BEGIN_DOCUMENT", "s2c", [
        ("revision", "u32"), ("width", "fx"), ("height", "fx"), ("background", "color"),
        ("flags", "u16"), ("cost", "u32"), ("url", "bstr16a"), ("title", "bstr16c")]),
    END_DOCUMENT: ("END_DOCUMENT", "s2c", [("revision", "u32"), ("object_count", "u32"),
                                           ("build_ms", "u32")]),
    ERROR: ("ERROR", "s2c", ERROR_FIELDS),
    RECT: ("RECT", "s2c", OBJ_HEADER + [("bounds", "fxrect"), ("flags", "u8"), ("fill", "color"),
                                        ("borders", "borders")]),
    TEXT: ("TEXT", "s2c", OBJ_HEADER + [("font_id", "u16"), ("color", "color"), ("x", "fx"),
                                        ("baseline", "fx"), ("flags", "u8"), ("text", "text")]),
    DRAW_IMAGE: ("DRAW_IMAGE", "s2c", OBJ_HEADER + [("image_id", "u32"), ("dest", "fxrect")]),
    DRAW_MASK: ("DRAW_MASK", "s2c", OBJ_HEADER + [("image_id", "u32"), ("color", "color"),
                                                  ("dest", "fxrect")]),
    IMAGE_PLACEHOLDER: ("IMAGE_PLACEHOLDER", "s2c", OBJ_HEADER + [("dest", "fxrect"), ("reason", "u8"),
                                                                (None, "res8")]),
    INTERACTIVE_REGION: ("INTERACTIVE_REGION", "s2c", OBJ_HEADER + [
        ("bounds", "fxrect"), ("kind", "u8"), ("action", "u8"), ("flags", "u16"),
        ("target_node", "u32"), ("text", "bstr16r")]),
    LAYER: ("LAYER", "s2c", OBJ_HEADER + [("bounds", "fxrect"), ("mode", "u8"), (None, "res8"),
                                          ("sticky_top", "fx"), ("limit_bottom", "fx")]),
    DEFINE_FONT: ("DEFINE_FONT", "s2c", [("font_id", "u16"), ("face_id", "u16"), ("size", "fx"),
                                         ("strike", "u16"), ("decoration", "u8")]),
    REGISTER_IMAGE: ("REGISTER_IMAGE", "s2c", [
        ("image_id", "u32"), ("width", "u16"), ("height", "u16"), ("format", "u8"),
        ("codec", "u8"), (None, "res16"), ("decoded_size", "u32"), ("encoded_size", "u32")]),
    IMAGE_DATA: ("IMAGE_DATA", "s2c", [("image_id", "u32"), ("offset", "u32"), ("data", "rest")]),
    FREE_IMAGE: ("FREE_IMAGE", "s2c", [("image_id", "u32")]),
    SEMANTIC_TEXT: ("SEMANTIC_TEXT", "s2c", OBJ_HEADER + [
        ("bounds", "fxrect"), ("flags", "u8"), (None, "res8"), ("visual_id", "u32"),
        ("text", "bstr16c")]),
    FORWARD: ("FORWARD", "c2s", []),
    RELOAD: ("RELOAD", "c2s", []),
    STOP: ("STOP", "c2s", []),
    DOWNLOAD_ACCEPT: ("DOWNLOAD_ACCEPT", "c2s", [("download_id", "u32"), ("credit", "u32"),
                                                 ("max_size", "u64")]),
    DOWNLOAD_CREDIT: ("DOWNLOAD_CREDIT", "c2s", [("download_id", "u32"), ("credit", "u32")]),
    DOWNLOAD_CANCEL: ("DOWNLOAD_CANCEL", "c2s", [("download_id", "u32"), ("reason", "u8"),
                                                 (None, "res8")]),
    DOWNLOAD_OFFER: ("DOWNLOAD_OFFER", "s2c", [
        ("download_id", "u32"), ("flags", "u8"), (None, "res8"), ("size", "u64"),
        ("filename", "bstr16c"), ("url", "bstr16a")]),
    DOWNLOAD_DATA: ("DOWNLOAD_DATA", "s2c", [("download_id", "u32"), ("offset", "u64"),
                                             ("data", "rest")]),
    DOWNLOAD_END: ("DOWNLOAD_END", "s2c", [("download_id", "u32"), ("status", "u8"), (None, "res8"),
                                           ("total", "u64"), ("message", "bstr16a")]),
    SCROLL_TO: ("SCROLL_TO", "s2c", [("revision", "u32"), ("x", "fx"), ("y", "fx"), ("reason", "u8"),
                                     ("flags", "u8"), ("url", "bstr16a")]),
}
# messages of a feature (§7.1): sent only when it is enabled
FEATURE_OF = {DOWNLOAD_ACCEPT: F_DOWNLOADS,
              DOWNLOAD_CREDIT: F_DOWNLOADS, DOWNLOAD_CANCEL: F_DOWNLOADS, DOWNLOAD_OFFER: F_DOWNLOADS,
              DOWNLOAD_DATA: F_DOWNLOADS, DOWNLOAD_END: F_DOWNLOADS, SCROLL_TO: F_SCROLL,
              DRAW_MASK: F_MASKS, INPUT_TEXT: F_INTERACTION, INTERACTION_RESULT: F_INTERACTION}
DOWNLOAD_S2C = {DOWNLOAD_OFFER, DOWNLOAD_DATA, DOWNLOAD_END}
NAMES = {op: s[0] for op, s in SCHEMAS.items()}
NAMES.update({op: n for op, (n, _) in UNIMPLEMENTED_OPS.items()})
OBJECT_OPS = {RECT, TEXT, DRAW_IMAGE, INTERACTIVE_REGION, LAYER, SEMANTIC_TEXT, DRAW_MASK,
              IMAGE_PLACEHOLDER}
RESOURCE_OPS = {DEFINE_FONT, REGISTER_IMAGE, IMAGE_DATA, FREE_IMAGE}
INT = {"u8": "<B", "u16": "<H", "u32": "<I", "u64": "<Q", "fx": "<i", "ufx16": "<H"}

# §5.1 TLV types
T_VIEWPORT, T_PIXEL_FORMATS, T_PALETTE, T_CHARSETS, T_LIMITS, T_FONT, T_PEER_INFO, T_FEATURES = range(1, 9)
TLV_NAMES = {1: "VIEWPORT", 2: "PIXEL_FORMATS", 3: "PALETTE", 4: "CHARSETS", 5: "LIMITS",
             6: "FONT", 7: "PEER_INFO", 8: "FEATURES"}
TLV_ALLOWED = {HELLO: set(range(1, 9)), HELLO_ACK: {T_PEER_INFO, T_FEATURES}}
REPEATABLE_TLVS = {T_FONT}
# §5.6 LIMITS, in wire order
LIMITS_FIELDS = ("max_message", "document_budget", "max_images", "image_budget", "decode_reserve",
                 "max_encoded", "max_decoded")


class ProtocolError(Exception):
    pass


# ---------------------------------------------------------------- units and registries

def fx_round(v: int) -> int:
    """§2.3: device pixel of an fx value (halves round towards +infinity)."""
    return (v + 32) >> 6


def fmt_fx(v: int) -> str:
    """Exact decimal form of an fx value: 1/64 px has at most six decimals."""
    sign = "-" if v < 0 else ""
    a = abs(v)
    whole, frac = a >> 6, a & 63
    if not frac:
        return f"{sign}{whole}"
    return f"{sign}{whole}." + f"{frac * 15625:06d}".rstrip("0")


def fmt_rect(r):
    return "x=%s y=%s w=%s h=%s" % tuple(fmt_fx(v) for v in r)


def fmt_color(c):
    return "#%02x%02x%02x" % c


def fmt_bits(v, names):
    return "[" + ", ".join(n for i, n in enumerate(names) if v >> i & 1) + "]"


def fmt_bits_all(v, names):
    """fmt_bits, with the bits that have no name shown as bitN."""
    return "[" + ", ".join(names[i] if i < len(names) else f"bit{i}"
                           for i in range(v.bit_length()) if v >> i & 1) + "]"


def range_kind(v, std_hi, plat=(0x7000, 0x7FFF), exp=(0x8000, 0xFFFE)):
    """Classify a registry value outside the defined table."""
    if plat[0] <= v <= plat[1]:
        return "platform-specific"
    if exp[0] <= v <= exp[1]:
        return "experimental"
    return "reserved" if 0 < v <= std_hi else "invalid"


def charset_name(c):
    return CHARSETS[c][0] if c in CHARSETS else f"{range_kind(c, 0x6FFF).upper()}({c})"


def format_name(f):
    if f in PIXEL_FORMATS:
        return PIXEL_FORMATS[f][0]
    return f"{range_kind(f, 0x6F, (0x70, 0x7F), (0x80, 0xFE)).upper()}({f})"


def feature_name(f):
    return FEATURES.get(f, f"{range_kind(f, 0x6FFF).upper()}({f})")


def image_stride(width, fmt):
    return ((width * PIXEL_FORMATS[fmt][1] + 31) // 32) * 4


def encoded_cost(encoded_size):
    """§4.3"""
    return 64 + encoded_size


def image_cost(width, height, fmt):
    """§4.3: 64 units of bookkeeping plus the pixel data."""
    return 64 + image_stride(width, fmt) * height


def reserved_op(op):
    base = op & ~OPTIONAL_BIT
    for lo, hi, what in RESERVED_OPS:
        if lo <= base <= hi:
            return what
    return None


def char_count(text: bytes, charset: int):
    """Number of characters per §3.2, or None if the bytes are not valid utf-8."""
    if charset != UTF8:
        return len(text)
    try:
        return len(text.decode("utf-8"))
    except UnicodeDecodeError:
        return None


def text_problems(text: bytes, charset: int, what: str):
    """§3.1: forbidden bytes or characters in a charset string."""
    if charset not in CHARSETS:
        return []
    if charset == UTF8:
        try:
            s = text.decode("utf-8")
        except UnicodeDecodeError as e:
            return [f"{what}: invalid utf-8 at byte {e.start}"]
        bad = [c for c in s if ord(c) < 0x20 or 0x7F <= ord(c) <= 0x9F]
        return [f"{what}: forbidden character U+{ord(bad[0]):04X}"] if bad else []
    name, codec, undefined = CHARSETS[charset]
    for b in text:
        if b in undefined:
            return [f"{what}: byte 0x{b:02x} is undefined in {name}"]
        c = ord(codecs.decode(bytes([b]), codec))
        if c < 0x20 or 0x7F <= c <= 0x9F:
            return [f"{what}: forbidden byte 0x{b:02x}"]
    return []


def line_break_problems(text: bytes, what: str, allowed: bool):
    """§9.5, §10.10: the only control characters allowed are CR LF pairs, and only where
    line breaks are allowed. Returns (problems, text with each pair replaced by two spaces)."""
    if not allowed:
        if b"\r" in text or b"\n" in text:
            return [f"{what}: line break without MULTILINE"], text
        return [], text
    for i, b in enumerate(text):
        if b == 0x0A and (i == 0 or text[i - 1] != 0x0D):
            return [f"{what}: LF without CR"], text
        if b == 0x0D and (i + 1 == len(text) or text[i + 1] != 0x0A):
            return [f"{what}: CR without LF"], text
    return [], text.replace(b"\r\n", b"  ")      # two spaces: byte positions unchanged


def entered_text_problems(text: bytes, charset: int, what: str, line_breaks: bool):
    """§9.5 TEXT_INPUT values and §10.10 INPUT_TEXT: §3.1 for the charset, CR LF excepted."""
    p, rest = line_break_problems(text, what, line_breaks)
    return p or text_problems(rest, charset, what)


# ---------------------------------------------------------------- reading

class Reader:
    def __init__(self, data: bytes, what="payload"):
        self.data, self.pos, self.what = data, 0, what

    def left(self):
        return len(self.data) - self.pos

    def take(self, n):
        if n > self.left():
            raise ProtocolError(f"{self.what} too short: need {n} bytes at offset {self.pos}, "
                                f"have {self.left()}")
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


def decode_tlvs(data: bytes):
    """Split a TLV list (§5.1). Raises ProtocolError if an entry overruns the payload."""
    out, pos = [], 0
    while pos < len(data):
        if len(data) - pos < 6:
            raise ProtocolError(f"TLV header truncated at offset {pos}")
        t, n = struct.unpack("<HI", data[pos:pos + 6])
        if n > len(data) - pos - 6:
            raise ProtocolError(f"TLV 0x{t:04x} at offset {pos} has length {n}, "
                                f"only {len(data) - pos - 6} bytes left")
        out.append({"type": t, "raw": data[pos + 6:pos + 6 + n]})
        pos += 6 + n
    return out


def parse_tlv(t: int, raw: bytes):
    """Decode a known TLV value. Returns (value dict, bytes left after its fields).
    Raises ProtocolError if the value is shorter than its fields."""
    r = Reader(raw, f"TLV {TLV_NAMES[t]}")
    v = {}
    if t == T_VIEWPORT:
        v["width"], v["height"] = r.int("u16"), r.int("u16")
    elif t == T_PIXEL_FORMATS:
        v["formats"] = list(r.take(r.int("u8")))
    elif t == T_PALETTE:
        v["colors"] = [tuple(r.take(3)) for _ in range(r.int("u16"))]
    elif t == T_CHARSETS:
        v["charsets"] = [r.int("u16") for _ in range(r.int("u8"))]
    elif t == T_LIMITS:
        for k in LIMITS_FIELDS:
            v[k] = r.int("u32")
    elif t == T_FONT:
        v["face_id"], v["style"], v["flags"], v["charset"] = r.int("u16"), r.int("u8"), r.int("u8"), r.int("u16")
        v["family"] = r.take(r.int("u8"))
        v["strikes"] = []
        for _ in range(r.int("u16")):
            s = {"size": r.int("u16"), "ascent": r.int("fx"), "descent": r.int("fx"), "table": r.int("u8")}
            if s["table"] == 1:
                s["advances"] = {b: a for b, a in enumerate(r.int("ufx16") for _ in range(256))
                                 if a != 0xFFFF}
                s["order"] = None
            elif s["table"] == 2:
                pairs = [(r.int("u32"), r.int("ufx16")) for _ in range(r.int("u16"))]
                s["advances"], s["order"] = dict(pairs), [cp for cp, _ in pairs]
            elif s["table"] != 0:
                raise ProtocolError(f"FONT strike {s['size']}: unknown advance table type {s['table']}")
            v["strikes"].append(s)
    elif t == T_PEER_INFO:
        v["name"], v["platform"] = r.take(r.int("u8")), r.take(r.int("u8"))
    elif t == T_FEATURES:
        v["features"] = [r.int("u16") for _ in range(r.int("u16"))]
    return v, r.left()


def decode_payload(op: int, payload: bytes):
    """Decode one frame payload. Returns (msg, problems); raises ProtocolError if short."""
    _, _, fields = SCHEMAS[op]
    r = Reader(payload)
    msg, problems = {"op": op}, []
    for fname, ftype in fields:
        if ftype in INT:
            msg[fname] = r.int(ftype)
        elif ftype == "res8":
            if r.int("u8"):
                problems.append("reserved byte is not 0")
        elif ftype == "res16":
            if r.int("u16"):
                problems.append("reserved field is not 0")
        elif ftype == "color":
            msg[fname] = r.color(problems)
        elif ftype == "fxrect":
            msg[fname] = r.rect()
        elif ftype == "bstr8a":
            msg[fname] = r.take(r.int("u8"))
        elif ftype in ("bstr16a", "bstr16c", "bstr16r"):
            msg[fname] = r.take(r.int("u16"))
        elif ftype == "optclip":
            msg[fname] = r.rect() if msg["header_flags"] & 1 else None
        elif ftype == "borders":
            msg[fname] = []
            for _ in range(4):
                w, s = r.int("ufx16"), r.int("u8")
                if r.int("u8"):
                    problems.append("border reserved byte is not 0")
                msg[fname].append((w, s, r.color(problems)))
        elif ftype == "text":
            n, nb = r.int("u16"), r.int("u16")
            msg["char_count"], msg["text"] = n, r.take(nb)
            if msg["flags"] & 1:
                msg["advances"] = None
            else:
                msg["advances"] = [r.int("fx" if msg["flags"] & 2 else "ufx16") for _ in range(n)]
        elif ftype == "tlvs":
            msg[fname] = decode_tlvs(payload[r.pos:])
            r.pos = len(payload)
        elif ftype == "rest":
            msg[fname] = r.take(r.left())
        else:
            raise AssertionError(ftype)
    if r.left():
        problems.append(f"{r.left()} trailing bytes in payload")
    return msg, problems


# ---------------------------------------------------------------- encoding

def encode_tlv(t: int, v: dict) -> dict:
    """Build a TLV entry from a value dict (the inverse of parse_tlv)."""
    out = bytearray()
    if t == T_VIEWPORT:
        out += struct.pack("<HH", v["width"], v["height"])
    elif t == T_PIXEL_FORMATS:
        out += bytes([len(v["formats"])] + list(v["formats"]))
    elif t == T_PALETTE:
        out += struct.pack("<H", len(v["colors"])) + b"".join(bytes(c) for c in v["colors"])
    elif t == T_CHARSETS:
        out += struct.pack("<B", len(v["charsets"])) + b"".join(struct.pack("<H", c) for c in v["charsets"])
    elif t == T_LIMITS:
        out += struct.pack("<7I", *(v[k] for k in LIMITS_FIELDS))
    elif t == T_FONT:
        out += struct.pack("<HBBH", v["face_id"], v["style"], v["flags"], v["charset"])
        out += struct.pack("<B", len(v["family"])) + v["family"]
        out += struct.pack("<H", len(v["strikes"]))
        for s in v["strikes"]:
            out += struct.pack("<HiiB", s["size"], s["ascent"], s["descent"], s["table"])
            adv = s.get("advances", {})
            if s["table"] == 1:
                out += b"".join(struct.pack("<H", adv.get(b, 0xFFFF)) for b in range(256))
            elif s["table"] == 2:
                out += struct.pack("<H", len(adv))
                out += b"".join(struct.pack("<IH", cp, adv[cp]) for cp in sorted(adv))
    elif t == T_PEER_INFO:
        out += struct.pack("<B", len(v["name"])) + v["name"]
        out += struct.pack("<B", len(v["platform"])) + v["platform"]
    elif t == T_FEATURES:
        out += struct.pack("<H", len(v["features"])) + b"".join(struct.pack("<H", f) for f in v["features"])
    else:
        raise ValueError(f"cannot encode TLV type {t}")
    return {"type": t, "raw": bytes(out)}


def encode_payload(msg: dict) -> bytes:
    op = msg["op"]
    out = bytearray()
    for fname, ftype in SCHEMAS[op][2]:
        v = msg.get(fname)
        if ftype in INT:
            out += struct.pack(INT[ftype], v)
        elif ftype == "res8":
            out.append(0)
        elif ftype == "res16":
            out += b"\0\0"
        elif ftype == "color":
            out += bytes(v) + b"\0"
        elif ftype == "fxrect":
            out += struct.pack("<iiii", *v)
        elif ftype == "bstr8a":
            out += struct.pack("<B", len(v)) + v
        elif ftype in ("bstr16a", "bstr16c", "bstr16r"):
            out += struct.pack("<H", len(v)) + v
        elif ftype == "optclip":
            if msg["header_flags"] & 1:
                out += struct.pack("<iiii", *v)
        elif ftype == "borders":
            for w, s, c in v:
                out += struct.pack("<HBB", w, s, 0) + bytes(c) + b"\0"
        elif ftype == "text":
            adv = msg["advances"]
            if (adv is None) != bool(msg["flags"] & 1):
                raise ValueError("advances must be None exactly when IMPLICIT is set")
            n = msg.get("char_count", len(adv) if adv is not None else None)
            out += struct.pack("<HH", n, len(msg["text"])) + msg["text"]
            if adv is not None:
                if len(adv) != n:
                    raise ValueError("advances must have one entry per character")
                fmt = "<i" if msg["flags"] & 2 else "<H"
                out += b"".join(struct.pack(fmt, a) for a in adv)
        elif ftype == "tlvs":
            for e in v:
                out += struct.pack("<HI", e["type"], len(e["raw"])) + e["raw"]
        elif ftype == "rest":
            out += v
    return bytes(out)


def encode_frame(msg: dict) -> bytes:
    payload = encode_payload(msg)
    return struct.pack("<IH", len(payload), msg["op"]) + payload


def client_preamble(major=VERSION[0], minor=VERSION[1]) -> bytes:
    return MAGIC + struct.pack("<BBH", major, minor, 0)


def server_preamble(status=0, major=VERSION[0], minor=VERSION[1], reason=b"") -> bytes:
    out = MAGIC + struct.pack("<BBH", major, minor, status)
    if status:
        out += struct.pack("<H", len(reason)) + reason
    return out


def document_cost(msg: dict) -> int:
    """§9.8: cost of one object."""
    op, c = msg["op"], OBJECT_COST
    if op == TEXT:
        c += len(msg["text"]) + (0 if msg["advances"] is None else 4 * msg["char_count"])
    elif op == INTERACTIVE_REGION:
        c += len(msg["text"])
    elif op == SEMANTIC_TEXT:
        c += len(msg["text"])
    return c


# ---------------------------------------------------------------- session parameters

class Session:
    """What the receiver of a stream knows about its session. Values from the vector's
    metadata line; a HELLO_ACK in an s2c stream overrides charset, format and features."""

    def __init__(self, direction, preamble=False, max_message=65536, charset=1, pixel_format=1,
                 palette=256, features=(), image_budget=None, decode_reserve=0, max_encoded=None,
                 max_decoded=None, max_images=None, document_budget=0, faces=None,
                 viewport=None, offered=None, credit=None, max_size=None, received=None,
                 decode=True):
        # decode=False: completion checks only (§9.4.2 step 3); DEFLATE data is not decoded,
        # so step 4 and the checks on the decoded form are not made. This is the view of a
        # client that has not decoded the image yet (used to compare implementations that
        # have no codec).
        self.decode = decode
        self.direction, self.preamble, self.max_message = direction, preamble, max_message
        self.charset, self.pixel_format, self.palette = charset, pixel_format, palette
        self.features = set(features)
        # §5.6 image limits; None = not declared (not checked). max_encoded and max_decoded
        # default to image_budget.
        self.image_budget, self.decode_reserve = image_budget, decode_reserve
        self.max_encoded = image_budget if max_encoded is None else max_encoded
        self.max_decoded = image_budget if max_decoded is None else max_decoded
        self.max_images, self.document_budget = max_images, document_budget
        self.faces = faces          # None = unknown; else {face_id: (scalable, {size: table})}
        self.viewport = viewport    # None = unknown; else (w, h)
        self.offered = None if offered is None else set(offered)  # s2c: features in HELLO
        self.credit = dict(credit or {})       # s2c: download_id -> credit granted (G); absent = 0
        self.max_size = dict(max_size or {})   # s2c: download_id -> max_size; absent = no limit
        self.received = dict(received or {})   # c2s: download_id -> bytes the server had sent (R)

    @classmethod
    def from_meta(cls, meta: dict):
        """Build from a vector's '#!' metadata (string values)."""
        def ints(s):
            return [int(x, 0) for x in s.split(",") if x]
        kw = {"direction": meta["direction"], "preamble": meta.get("preamble") == "yes",
              "max_message": int(meta.get("max_message", 65536))}
        for k in ("charset", "pixel_format", "palette", "document_budget"):
            if k in meta:
                kw[k] = int(meta[k], 0)
        for k in ("image_budget", "decode_reserve", "max_encoded", "max_decoded", "max_images"):
            if k in meta:
                kw[k] = int(meta[k], 0)
        if "features" in meta:
            kw["features"] = ints(meta["features"])
        if "offered" in meta:
            kw["offered"] = ints(meta["offered"])
        for k in ("credit", "max_size", "received"):
            if k in meta:     # credit=1:65536,2:0
                kw[k] = {int(i, 0): int(v, 0) for i, v in (x.split(":") for x in meta[k].split(","))}
        if "viewport" in meta:
            w, h = meta["viewport"].split("x")
            kw["viewport"] = (int(w), int(h))
        if "faces" in meta:
            # faces=1:scalable,2:13/16 -> face 1 scalable, face 2 with strikes 13 and 16
            faces = {}
            for item in meta["faces"].split(","):
                fid, spec = item.split(":")
                if spec == "scalable":
                    faces[int(fid)] = (True, {})
                else:
                    faces[int(fid)] = (False, {int(s): None for s in spec.split("/")})
            kw["faces"] = faces
        return cls(**kw)


# ---------------------------------------------------------------- stream checking

class Frame:
    def __init__(self, offset, op, length, msg=None, problems=None, skipped=None):
        self.offset, self.op, self.length = offset, op, length
        self.msg, self.problems, self.skipped = msg, problems or [], skipped
        self.notes = []     # informative lines for the description (not problems)
        self.charset = None  # session charset when the frame arrived (for its strings)


class StreamChecker:
    """Applies the rules of PROTOCOL.md to the frames one side receives."""

    def __init__(self, session: Session):
        self.s = session
        self.expect_hello = session.preamble
        self.closed = False
        self.doc = None              # document being received
        self.last_revision = None
        self.images = {}             # registered: image_id -> record (see on_register_image)
        self.history = {}            # every accepted registration, freed ones included
        self.refused = set()         # ids refused under §10.5 (exact here; bounded in clients)
        self.highest_id = 0          # §9.4.5
        self.nframe = 0              # frames checked so far
        self.checkpoints = []        # §10.5 budget points in the open document
        self.fonts = {}              # font_id -> DEFINE_FONT msg (session scope)
        self.dl = None               # s2c: the open download {"id", "size", "received"}
        self.dl_last = 0             # s2c: highest download_id offered
        self.cdl = {}                # c2s: download_id -> {"accepted", "cancelled", "granted"}
        self.cdl_last = 0            # c2s: highest download_id used
        self.completed = None        # the last completed document {"revision", "width", "height"}
        self.position = None         # §10.9 reference: the scroll position, device pixels
        # §10.3, §10.10, §10.11: the last seq of a frame without problems (a faulty frame is
        # ignored for the checks of later frames, §11.5)
        self.last_seq = None
        self.documents_begun = 0     # §9.1 SAME_PAGE is not allowed on the first document
        self.docs_since_result = 0   # s2c: documents completed since the previous result
        self.fragment_since_result = False

    def check(self, f: Frame):
        p, m, op = f.problems, f.msg, f.op
        self.nframe += 1
        if self.closed:
            p.append("frame after a fatal error (the connection is closed)")
        want = HELLO if self.s.direction == "c2s" else HELLO_ACK
        if self.expect_hello:
            # s2c: HELLO_ACK, or a fatal ERROR that ends the session before it: §6.4
            # (UNSUPPORTED_CAPABILITY) and §7.1 (a violation in the client's first frame).
            if op == want:
                pass
            elif self.s.direction == "s2c" and op == ERROR and m is not None and m.get("fatal") == 1:
                pass
            elif self.s.direction == "s2c":
                p.append(f"first frame must be {NAMES[want]} or a fatal ERROR")
            else:
                p.append(f"first frame must be {NAMES[want]}")
            self.expect_hello = False
        elif op == want and self.s.preamble:
            p.append(f"{NAMES[want]} after the handshake")
        if op in OBJECT_OPS | RESOURCE_OPS - {FREE_IMAGE} and self.doc is None:
            p.append("object or resource outside a document")
        feat = FEATURE_OF.get(op)
        if feat is not None and feat not in self.s.features:
            p.append(f"{NAMES[op]} without the {FEATURES[feat]} feature")
        if op in DOWNLOAD_S2C and self.doc is not None:
            p.append("download message inside a document")
        getattr(self, "on_" + NAMES[op].lower(), lambda f, m, p: None)(f, m, p)
        if op in OBJECT_OPS:
            self.on_object(f, m, p)

    # ------------------------------------------------ handshake
    def check_tlvs(self, f, m, p):
        seen = set()
        out = []
        for e in m["tlvs"]:
            t = e["type"]
            if t in (0, 0xFFFF):
                p.append(f"TLV type 0x{t:04x} is invalid")
                continue
            if t in seen and t not in REPEATABLE_TLVS and t in TLV_NAMES:
                p.append(f"TLV {TLV_NAMES[t]} appears more than once")
            seen.add(t)
            if t not in TLV_NAMES:
                if range_kind(t, 0x6FFF) == "reserved":
                    p.append(f"TLV type 0x{t:04x} is not defined")
                continue
            if t not in TLV_ALLOWED[m["op"]]:
                p.append(f"TLV {TLV_NAMES[t]} is not valid in {NAMES[m['op']]}")
            try:
                e["value"], extra = parse_tlv(t, e["raw"])
            except ProtocolError as err:
                p.append(str(err))
                continue
            if extra:
                p.append(f"TLV {TLV_NAMES[t]} has {extra} bytes after its fields")
            out.append(e)
        return {e["type"]: e["value"] for e in out if e["type"] != T_FONT}, \
            [e["value"] for e in out if e["type"] == T_FONT]

    def on_hello(self, f, m, p):
        caps, fonts = self.check_tlvs(f, m, p)
        for t in (T_VIEWPORT, T_PIXEL_FORMATS, T_CHARSETS, T_LIMITS):
            if t not in caps:
                p.append(f"required TLV {TLV_NAMES[t]} missing")
        vp = caps.get(T_VIEWPORT)
        if vp and not (64 <= vp["width"] <= 8192 and 48 <= vp["height"] <= 8192):
            p.append("VIEWPORT out of range")
        pf = caps.get(T_PIXEL_FORMATS)
        if pf is not None:
            if not pf["formats"]:
                p.append("PIXEL_FORMATS is empty")
            for x in pf["formats"]:
                if x in PIXEL_FORMATS and PIXEL_FORMATS[x][2] != "pixel":
                    p.append(f"pixel format {format_name(x)} is {PIXEL_FORMATS[x][2]}, not a pixel format"
                             if PIXEL_FORMATS[x][2] == "coverage" else f"pixel format {format_name(x)} is reserved")
                elif x not in PIXEL_FORMATS and range_kind(x, 0x6F, (0x70, 0x7F), (0x80, 0xFE)) in ("reserved", "invalid"):
                    p.append(f"pixel format {x} is {range_kind(x, 0x6F, (0x70, 0x7F), (0x80, 0xFE))}")
            if PAL8 in pf["formats"] and T_PALETTE not in caps:
                p.append("PIXEL_FORMATS lists PAL8 but PALETTE is missing")
        pal = caps.get(T_PALETTE)
        if pal is not None and not 1 <= len(pal["colors"]) <= 256:
            p.append("PALETTE must have 1-256 entries")
        cs = caps.get(T_CHARSETS)
        if cs is not None:
            if not cs["charsets"]:
                p.append("CHARSETS is empty")
            for c in cs["charsets"]:
                if c not in CHARSETS and range_kind(c, 0x6FFF) in ("reserved", "invalid"):
                    p.append(f"charset {c} is {range_kind(c, 0x6FFF)}")
        lim = caps.get(T_LIMITS)
        if lim is not None and lim["max_message"] < MIN_MAX_MESSAGE:
            p.append(f"LIMITS max_message below {MIN_MAX_MESSAGE}")
        if lim is not None:                                 # §5.6 relations
            a, r = lim["image_budget"], lim["decode_reserve"]
            bad = []
            if lim["max_images"] < 1:
                bad.append("max_images is 0")
            if r > a:
                bad.append(f"decode_reserve {r} above image_budget {a}")
            elif lim["max_encoded"] > a - r:
                bad.append(f"max_encoded {lim['max_encoded']} above image_budget - decode_reserve {a - r}")
            if lim["max_decoded"] > a:
                bad.append(f"max_decoded {lim['max_decoded']} above image_budget {a}")
            for b in bad:
                p.append(f"LIMITS {b}: the server answers UNSUPPORTED_CAPABILITY")
        self.check_features(caps.get(T_FEATURES), p)
        face_ids = set()
        for v in fonts:
            self.check_font(v, face_ids, p)

    def check_features(self, v, p, ack=False):
        """Returns the features that the list can enable in this session."""
        if v is None:
            return set()
        usable, seen = set(), set()
        for x in v["features"]:
            if x in seen:
                p.append(f"feature {feature_name(x)} listed twice")
                continue
            seen.add(x)
            if x not in FEATURES and range_kind(x, 0x6FFF) in ("reserved", "invalid"):
                p.append(f"feature {x} is {range_kind(x, 0x6FFF)}")
            elif ack and self.s.offered is not None and x not in self.s.offered:
                p.append(f"feature {feature_name(x)} enabled but not offered by the client")
            else:
                usable.add(x)
        for x, req in sorted(FEATURE_REQUIRES.items()):
            if x in seen and req not in seen:
                p.append(f"feature {FEATURES[x]} without {FEATURES[req]}, which it requires")
                usable.discard(x)
        return usable

    def check_font(self, v, face_ids, p):
        who = f"FONT face {v['face_id']}"
        if v["face_id"] == 0:
            p.append(f"{who}: face_id 0 is invalid")
        if v["face_id"] in face_ids:
            p.append(f"{who}: face_id declared twice")
        face_ids.add(v["face_id"])
        if v["style"] & ~3 or v["flags"] & ~1:
            p.append(f"{who}: undefined style or flag bits set")
        if v["charset"] not in CHARSETS:
            p.append(f"{who}: charset {v['charset']} not defined")
        if not v["strikes"] and not v["flags"] & 1:
            p.append(f"{who}: a face without SCALABLE needs at least one strike")
        sizes = set()
        for s in v["strikes"]:
            if s["size"] == 0 or s["size"] in sizes:
                p.append(f"{who}: strike size {s['size']} is zero or repeated")
            sizes.add(s["size"])
            if s["ascent"] <= 0 or s["descent"] < 0:
                p.append(f"{who} strike {s['size']}: ascent must be > 0 and descent >= 0")
            if s["table"] == 1 and v["charset"] == UTF8:
                p.append(f"{who} strike {s['size']}: single-byte table with utf-8")
            if s["table"] == 2:
                if v["charset"] != UTF8:
                    p.append(f"{who} strike {s['size']}: sparse table needs utf-8")
                if s["order"] != sorted(set(s["order"])):
                    p.append(f"{who} strike {s['size']}: sparse table not strictly ascending")

    def on_hello_ack(self, f, m, p):
        caps, fonts = self.check_tlvs(f, m, p)
        if m["max_message"] < MIN_MAX_MESSAGE:
            p.append(f"max_message below {MIN_MAX_MESSAGE}")
        if m["ping_interval"] == 0:
            p.append("ping_interval must be at least 1")
        if m["charset"] not in CHARSETS:
            p.append(f"session charset {m['charset']} is not defined")
        if m["pixel_format"] not in PIXEL_FORMATS or PIXEL_FORMATS[m["pixel_format"]][2] != "pixel":
            p.append(f"session pixel format {format_name(m['pixel_format'])} is not a defined pixel format")
        self.s.features = self.check_features(caps.get(T_FEATURES), p, ack=True)
        self.s.charset, self.s.pixel_format = m["charset"], m["pixel_format"]

    # ------------------------------------------------ downloads, as the client receives them (§10.8)
    def on_download_offer(self, f, m, p):
        i = m["download_id"]
        if i == 0:
            p.append("download_id 0 is invalid")
        elif i <= self.dl_last:
            p.append(f"download_id {i} does not increase (previous {self.dl_last})")
        if m["flags"] & ~DL_SIZE_KNOWN:
            p.append("undefined DOWNLOAD_OFFER flags set")
        if not m["flags"] & DL_SIZE_KNOWN and m["size"]:
            p.append("size must be 0 without SIZE_KNOWN")
        if len(m["filename"]) > DL_FILENAME_MAX:
            p.append(f"filename longer than {DL_FILENAME_MAX} bytes")
        p += text_problems(m["filename"], self.s.charset, "filename")
        if len(m["url"]) > DL_URL_MAX:
            p.append(f"url longer than {DL_URL_MAX} bytes")
        if any(b > 0x7F or b < 0x20 for b in m["url"]):
            p.append("url is not printable ascii")
        self.dl_last = max(self.dl_last, i)
        if self.dl is not None:
            p.append(f"DOWNLOAD_OFFER while download {self.dl['id']} is open")
            return
        known = m["flags"] & DL_SIZE_KNOWN
        self.dl = {"id": i, "size": m["size"] if known else None, "received": 0}

    def open_download(self, m, p):
        d = self.dl
        if d is None:
            p.append(f"{NAMES[m['op']]} without an open download")
        elif m["download_id"] != d["id"]:
            p.append(f"download_id {m['download_id']} is not the open download {d['id']}")
            return None
        return d

    def on_download_data(self, f, m, p):
        d = self.open_download(m, p)
        if not m["data"]:
            p.append("empty DOWNLOAD_DATA chunk")
        if d is None:
            return
        r, n = d["received"], len(m["data"])
        if m["offset"] != r:
            p.append(f"download offset {m['offset']}, expected {r}")
        g = self.s.credit.get(d["id"], 0)
        if n and r + n > g:
            p.append(f"download data beyond the credit ({r + n} > {g})")
        if n and d["size"] is not None and r + n > d["size"]:
            p.append(f"download data beyond size ({r + n} > {d['size']})")
        mx = self.s.max_size.get(d["id"])
        if n and mx is not None and r + n > mx:
            p.append(f"download data beyond max_size ({r + n} > {mx})")
        d["received"] = r + n

    def on_download_end(self, f, m, p):
        d = self.open_download(m, p)
        if len(m["message"]) > DL_MESSAGE_MAX:
            p.append(f"message longer than {DL_MESSAGE_MAX} bytes")
        if d is None:
            return
        if m["total"] != d["received"]:
            p.append(f"total {m['total']} but {d['received']} bytes were sent")
        if m["status"] == 0 and d["size"] is not None and m["total"] != d["size"]:
            p.append(f"COMPLETE with total {m['total']} but size {d['size']}")
        self.dl = None

    # ------------------------------------------------ downloads, as the server receives them
    def client_download(self, m, p):
        i = m["download_id"]
        if i == 0:
            p.append("download_id 0 is invalid")
            return None
        if i < self.cdl_last:
            p.append(f"download_id {i} after download {self.cdl_last}")
        self.cdl_last = max(self.cdl_last, i)
        return self.cdl.setdefault(i, {"accepted": False, "cancelled": False, "granted": 0})

    def grant(self, i, d, credit, p):
        if credit == 0:
            p.append("credit must be at least 1")
        d["granted"] += credit
        out = d["granted"] - self.s.received.get(i, 0)
        if d["granted"] > U64_MAX:
            p.append(f"credit total {d['granted']} above {U64_MAX}")
        elif out > U32_MAX:
            p.append(f"outstanding credit {out} above {U32_MAX}")

    def on_download_accept(self, f, m, p):
        d = self.client_download(m, p)
        if d is None:
            return
        if d["accepted"]:
            p.append(f"DOWNLOAD_ACCEPT sent twice for download {m['download_id']}")
        if d["cancelled"]:
            p.append(f"DOWNLOAD_ACCEPT after DOWNLOAD_CANCEL for download {m['download_id']}")
        d["accepted"] = True
        self.grant(m["download_id"], d, m["credit"], p)

    def on_download_credit(self, f, m, p):
        d = self.client_download(m, p)
        if d is None:
            return
        if not d["accepted"]:
            p.append(f"DOWNLOAD_CREDIT before DOWNLOAD_ACCEPT for download {m['download_id']}")
        if d["cancelled"]:
            p.append(f"DOWNLOAD_CREDIT after DOWNLOAD_CANCEL for download {m['download_id']}")
        self.grant(m["download_id"], d, m["credit"], p)

    def on_download_cancel(self, f, m, p):
        if m["reason"] == 0:
            p.append("cancel reason 0 is invalid")
        d = self.client_download(m, p)
        if d is None:
            return
        if d["cancelled"]:
            p.append(f"DOWNLOAD_CANCEL sent twice for download {m['download_id']}")
        d["cancelled"] = True

    # ------------------------------------------------ requests
    def on_navigate(self, f, m, p):
        p += text_problems(m["url"], self.s.charset, "url")

    def interacting(self):
        return F_INTERACTION in self.s.features

    def check_seq(self, seq, p):
        if seq == 0:
            p.append("seq 0 is invalid")
        elif self.last_seq is not None and seq <= self.last_seq:
            p.append(f"seq {seq} is not greater than the previous {self.last_seq}")

    def on_click(self, f, m, p):
        if m["button"] != 0:
            p.append(f"button {m['button']} is reserved")
        if m["flags"]:
            p.append("undefined CLICK flags set")
        if m["scroll_x"] < 0 or m["scroll_y"] < 0:
            p.append("negative scroll position")
        if self.interacting():
            self.check_seq(m["seq"], p)
            if m["target_node"] == 0:
                p.append("target_node 0 with INTERACTION")
            if not p:
                self.last_seq = m["seq"]
        else:
            if m["seq"]:
                p.append("seq is not 0 without INTERACTION")
            if m["target_node"]:
                p.append("target_node is not 0 without INTERACTION")

    def on_input_text(self, f, m, p):
        if not self.interacting():
            return              # the message itself is the violation (§7.1)
        if len(m["text"]) > INPUT_TEXT_MAX:
            p.append(f"text longer than {INPUT_TEXT_MAX} bytes")
        else:
            p += entered_text_problems(m["text"], self.s.charset, "text", True)
        if m["flags"] & ~INPUT_SUBMIT:
            p.append("undefined INPUT_TEXT flags set")
        self.check_seq(m["seq"], p)
        if m["target_node"] == 0:
            p.append("target_node 0 is invalid")
        if not p:
            self.last_seq = m["seq"]

    def on_interaction_result(self, f, m, p):
        if not self.interacting():
            return              # the message itself is the violation (§7.1)
        o, fl = m["outcome"], m["flags"]
        if self.doc is not None:
            p.append("INTERACTION_RESULT inside a document")
        if o not in OUTCOMES:
            p.append(f"outcome {o} is reserved")
        if fl & ~RESULT_NOT_SUBMITTED:
            p.append("undefined INTERACTION_RESULT flags set")
        elif fl and o in (STALE, REFUSED, SUPERSEDED):
            p.append(f"NOT_SUBMITTED with {OUTCOMES[o]}, which was not dispatched")
        self.check_seq(m["seq"], p)
        latest = self.completed["revision"] if self.completed is not None else 0
        if m["revision"] != latest:
            p.append(f"revision {m['revision']} is not the latest completed document ({latest})")
        if o == REFRESHED:
            if not self.docs_since_result:
                p.append("REFRESHED without a document since the previous result")
            elif not self.completed["same_page"]:
                p.append("REFRESHED after a document without SAME_PAGE")
        if o == NAVIGATED and not (self.docs_since_result or self.fragment_since_result):
            p.append("NAVIGATED without a document or a FRAGMENT since the previous result")
        if not p:
            self.last_seq = m["seq"]
            self.docs_since_result = 0
            self.fragment_since_result = False

    def on_resize(self, f, m, p):
        if not (64 <= m["width"] <= 8192 and 48 <= m["height"] <= 8192):
            p.append("RESIZE out of range")

    def check_error(self, m, p, sender):
        code = m["code"]
        if code not in ERROR_CODES:
            p.append(f"error code {code} is not defined (handled as fatal={m['fatal']})")
        else:
            name, by, fatal = ERROR_CODES[code]
            if by not in ("both", sender):
                p.append(f"{name} is not sent by the {'client' if sender == 'c2s' else 'server'}")
            if m["fatal"] in (0, 1) and bool(m["fatal"]) != fatal:
                p.append(f"{name} must have fatal={int(fatal)}")
        if m["fatal"] not in (0, 1):
            p.append("fatal must be 0 or 1")
        if m["fatal"]:
            self.closed = True

    def on_client_error(self, f, m, p):
        self.check_error(m, p, "c2s")

    def on_error(self, f, m, p):
        self.check_error(m, p, "s2c")
        if self.doc is not None and not m["fatal"]:
            p.append("non-fatal ERROR inside a document")

    # ------------------------------------------------ documents
    def on_begin_document(self, f, m, p):
        if self.doc is not None:
            p.append("BEGIN_DOCUMENT inside a document")
        if self.last_revision is not None and m["revision"] <= self.last_revision:
            p.append(f"revision {m['revision']} does not increase (previous {self.last_revision})")
        if m["flags"] & ~7:
            p.append("undefined BEGIN_DOCUMENT flags set")
        same_page = bool(m["flags"] & DOC_SAME_PAGE)
        if same_page and not self.interacting():
            p.append("SAME_PAGE without INTERACTION")
        elif same_page and not self.documents_begun:
            p.append("SAME_PAGE on the first document of the session")
        self.documents_begun += 1
        if m["width"] < 0 or m["height"] < 0:
            p.append("negative document size")
        if self.s.viewport and m["width"] > self.s.viewport[0] * 64:
            p.append("document wider than the viewport")
        if self.s.document_budget and m["cost"] > self.s.document_budget:
            p.append(f"document cost {m['cost']} exceeds document_budget {self.s.document_budget}: "
                     "the client answers DOCUMENT_OVERFLOW")
        p += text_problems(m["title"], self.s.charset, "title")
        if any(b > 0x7F or b < 0x20 for b in m["url"]):
            p.append("url is not printable ascii")
        self.last_revision = m["revision"]
        self.doc = {"revision": m["revision"], "objects": 0, "ids": set(), "layers": set(),
                    "order": None, "cost": 0, "announced": m["cost"], "width": m["width"],
                    "height": m["height"], "scrolls": 0, "initial": None, "restore": False,
                    "same_page": same_page, "values": 0,
                    "refs": set(), "refs_all": set(), "registered": set()}
        self.checkpoints = []
        self.checkpoint()

    def on_end_document(self, f, m, p):
        d = self.doc
        if d is None:
            p.append("END_DOCUMENT without BEGIN_DOCUMENT")
            return
        if m["revision"] != d["revision"]:
            p.append(f"revision {m['revision']} does not match BEGIN_DOCUMENT {d['revision']}")
        if m["object_count"] != d["objects"]:
            p.append(f"object_count {m['object_count']} but {d['objects']} objects were sent")
        if d["cost"] != d["announced"]:
            p.append(f"objects cost {d['cost']} but BEGIN_DOCUMENT announced {d['announced']}")
        for i in sorted(d["registered"]):                              # §9.1
            if i in self.images and self.images[i]["state"] == "RECEIVING":
                p.append(f"image {i} is incomplete at END_DOCUMENT")
        p += self.budget_problems(d)
        self.doc = None
        self.completed = d
        self.docs_since_result += 1
        if d["restore"]:            # §10.9 RESTORE: the position kept, clamped to the new document
            x, y = self.position or (0, 0)
            self.position = self.clamp(d, x * 64, y * 64)
        else:
            self.position = self.clamp(d, *(d["initial"] or (0, 0)))

    def budget_problems(self, d):
        """§10.5: U <= A - max(R, D) at every point of the document, D over the paintable
        documents. Checked here, once every reference of the document is known."""
        out = []
        if self.s.image_budget is None:
            return out
        for frame, u, dprev in self.checkpoints:
            dnew = max((self.history[i]["dcost"] for i in d["refs"]
                        if self.history[i]["reg"] <= frame
                        and (self.history[i]["free"] is None or self.history[i]["free"] > frame)),
                       default=0)
            limit = self.s.image_budget - max(self.s.decode_reserve, dprev, dnew)
            if u > limit:
                out.append(f"image budget exceeded after frame {frame}: U {u} > image_budget - "
                           f"max(R, D) = {limit}")
        return out

    # ------------------------------------------------ scroll position (§10.9)
    def clamp(self, d, x, y):
        """The device-pixel position a client scrolls to in document d (§10.9, §2.3),
        at the session's viewport."""
        vw, vh = self.s.viewport or (0, 0)
        return (min(fx_round(x), max(0, fx_round(d["width"]) - vw)),
                min(fx_round(y), max(0, fx_round(d["height"]) - vh)))

    def on_scroll_to(self, f, m, p):
        rev, reason, flags, url = m["revision"], m["reason"], m["flags"], m["url"]
        if m["x"] < 0 or m["y"] < 0:
            p.append("negative scroll position")
        if reason not in SCROLL_REASONS:
            p.append(f"scroll reason {reason} is reserved")
        if flags & ~SCROLL_URL_ONLY:
            p.append("undefined SCROLL_TO flags set")
        if len(url) > SCROLL_URL_MAX:
            p.append(f"url longer than {SCROLL_URL_MAX} bytes")
        if any(b > 0x7F or b < 0x20 for b in url):
            p.append("url is not printable ascii")
        d = self.doc
        if reason == 0:
            if d is None:
                p.append("INITIAL outside a document")
            else:
                if rev != d["revision"]:
                    p.append(f"INITIAL for revision {rev} inside document {d['revision']}")
                d["scrolls"] += 1
                if d["scrolls"] > 1:
                    p.append("second SCROLL_TO in one document")
            if flags & SCROLL_URL_ONLY or url:
                p.append("INITIAL with URL_ONLY or a url")
        elif reason == 1 and d is not None:
            p.append("FRAGMENT inside a document")
        elif reason == 2:
            if not self.interacting():
                p.append("RESTORE without INTERACTION")
            else:
                if d is None:
                    p.append("RESTORE outside a document")
                else:
                    if rev != d["revision"]:
                        p.append(f"RESTORE for revision {rev} inside document {d['revision']}")
                    if not d["same_page"]:
                        p.append("RESTORE in a document without SAME_PAGE")
                    d["scrolls"] += 1
                    if d["scrolls"] > 1:
                        p.append("second SCROLL_TO in one document")
                if m["x"] or m["y"]:
                    p.append("RESTORE with a non-zero position")
                if flags or url:
                    p.append("RESTORE with flags or a url")
        if p:       # this frame's problems, including the feature and its decoding
            f.notes.append("scroll: invalid, not applied")
        elif reason == 0:
            d["initial"] = (m["x"], m["y"])
            f.notes.append(f"scroll: applies to revision {rev} at END_DOCUMENT")
        elif reason == 2:
            d["restore"] = True
            f.notes.append(f"scroll: revision {rev} keeps the position at END_DOCUMENT")
        elif self.completed is None or rev != self.completed["revision"]:
            f.notes.append(f"scroll: ignored (revision {rev} is not the last completed document)")
        else:
            f.notes.append(f"scroll: applies to revision {rev}")
            self.fragment_since_result = True
            if not flags & SCROLL_URL_ONLY:
                self.position = self.clamp(self.completed, m["x"], m["y"])

    def on_define_font(self, f, m, p):
        fid = m["font_id"]
        if not 1 <= fid <= MAX_FONT_IDS:
            p.append(f"font_id {fid} outside 1-{MAX_FONT_IDS}")
        if fid in self.fonts:
            p.append(f"font_id {fid} redefined in this session")
        if m["size"] <= 0:
            p.append("font size must be positive")
        if m["decoration"] & ~3:
            p.append("undefined decoration bits set")
        faces = self.s.faces
        if faces is not None:
            face = faces.get(m["face_id"])
            if face is None:
                p.append(f"face_id {m['face_id']} was not declared by the client")
            elif m["strike"] == 0 and not face[0]:
                p.append(f"strike 0 needs a SCALABLE face")
            elif m["strike"] and m["strike"] not in face[1]:
                p.append(f"strike {m['strike']} was not declared for face {m['face_id']}")
        if 1 <= fid <= MAX_FONT_IDS:     # a client keeps 64 fonts: no other id is defined
            self.fonts[fid] = m

    # ------------------------------------------------ images (§4.3-§4.6, §9.4, §10.5)
    def used(self):
        """U: the encoded cost of the registered images (every state)."""
        return sum(v["ecost"] for v in self.images.values())

    def prev_d(self):
        """D of the last complete document: its non-RAW images still registered."""
        if self.completed is None:
            return 0
        return max((self.images[i]["dcost"] for i in self.completed["refs"] if i in self.images),
                   default=0)

    def checkpoint(self):
        """Record U at this point of the open document, for the check at END_DOCUMENT."""
        if self.doc is not None and self.s.image_budget is not None:
            self.checkpoints.append((self.nframe, self.used(), self.prev_d()))

    def on_register_image(self, f, m, p):
        i, fmt, codec = m["image_id"], m["format"], m["codec"]
        w, h, dsize, esize = m["width"], m["height"], m["decoded_size"], m["encoded_size"]
        violations_before = len(p)
        if i == 0:
            p.append("image_id 0 is invalid")
        elif i <= self.highest_id:                          # §9.4.5
            p.append(f"image_id {i} is not above the highest image_id so far ({self.highest_id})")
        self.highest_id = max(self.highest_id, i)
        if w == 0 or h == 0:
            p.append("image has zero width or height")
        kind = PIXEL_FORMATS[fmt][2] if fmt in PIXEL_FORMATS else None
        if kind == "coverage":
            if MASK_FEATURE[fmt] not in self.s.features:      # §9.9.2
                p.append(f"format {format_name(fmt)} without the {FEATURES[MASK_FEATURE[fmt]]} feature")
        elif fmt != self.s.pixel_format:
            p.append(f"format {format_name(fmt)} is not the session pixel format "
                     f"{format_name(self.s.pixel_format)}")
        if kind not in ("pixel", "coverage"):
            p.append(f"pixel format {format_name(fmt)} is not a defined pixel format: image not registered")
            return
        if codec not in IMG.CODECS:                           # §4.4
            p.append(f"codec {IMG.codec_name(codec)} is not defined")
        else:
            feat = CODEC_FEATURE.get(codec)
            if feat is not None and feat not in self.s.features:
                p.append(f"codec {IMG.CODECS[codec]} without the {FEATURES[feat]} feature")
            if codec == IMG.JPEG and kind == "coverage":
                p.append(f"JPEG for the mask format {format_name(fmt)} (masks are lossless)")
            if codec == IMG.JPEG and w > IMG.JPEG_MAX_WIDTH:
                p.append(f"JPEG width {w} above {IMG.JPEG_MAX_WIDTH}")
        want = image_stride(w, fmt) * h
        if dsize != want:
            p.append(f"decoded_size {dsize} != stride*height {want}")
        if codec == IMG.RAW and esize != dsize:
            p.append(f"RAW encoded_size {esize} != decoded_size {dsize}")
        if codec == IMG.DEFLATE and esize < IMG.DEFLATE_MIN_SIZE:
            p.append(f"DEFLATE encoded_size {esize} below {IMG.DEFLATE_MIN_SIZE}")
        if codec == IMG.JPEG and esize < IMG.JPEG_MIN_SIZE:
            p.append(f"JPEG encoded_size {esize} below {IMG.JPEG_MIN_SIZE}")
        ecost, dcost = encoded_cost(esize), 64 + dsize
        f.notes.append(f"encoded_cost: {ecost}")
        if codec != IMG.RAW:
            f.notes.append(f"decoded_cost: {dcost}")
        if self.s.max_encoded is not None and esize > self.s.max_encoded:
            p.append(f"encoded_size {esize} above max_encoded {self.s.max_encoded}")
        if codec != IMG.RAW and self.s.max_decoded is not None and dcost > self.s.max_decoded:
            p.append(f"decoded_cost {dcost} above max_decoded {self.s.max_decoded}")
        # §10.5 refusal: budget, then the image count. Only for a registration that passed
        # step 1: a violation closes the connection, so nothing is refused after it.
        refuse = None
        if len(p) == violations_before and self.s.image_budget is not None:
            u = self.used()
            room = self.s.image_budget - self.s.decode_reserve
            if u + ecost > room:
                refuse = (f"image budget: {u} + {ecost} > image_budget - decode_reserve {room}: "
                          "the client refuses it with CACHE_OVERFLOW")
        if refuse is None and len(p) == violations_before and self.s.max_images is not None \
                and len(self.images) >= self.s.max_images:
            refuse = (f"{len(self.images)} images already registered (max_images "
                      f"{self.s.max_images}): the client refuses it with CACHE_OVERFLOW")
        if refuse:
            p.append(refuse)
            self.refused.add(i)
            return
        if i == 0:
            return              # id 0 cannot be referred to: nothing to track
        rec = {"w": w, "h": h, "fmt": fmt, "codec": codec, "dsize": dsize, "esize": esize,
               "data": bytearray(), "ecost": ecost, "dcost": dcost, "kind": kind,
               "layout_ok": dsize == want and (codec != IMG.RAW or esize == dsize), "state": "RECEIVING", "reg": self.nframe, "free": None}
        self.images[i] = self.history[i] = rec
        if self.doc is not None:
            self.doc["registered"].add(i)
        self.checkpoint()

    def not_registered(self, what, i, f, p):
        """§9.4.5: IMAGE_DATA or FREE_IMAGE for an id that is not registered."""
        if i in self.refused:
            f.notes.append(f"note: image {i} was refused: {what} ignored")
        elif i != 0 and i <= self.highest_id:
            p.append(f"{what} for image {i}, which is not registered (freed): the client ignores it")
        else:
            p.append(f"{what} for image {i}, which was never registered")

    def on_image_data(self, f, m, p):
        if not m["data"]:
            p.append("empty IMAGE_DATA chunk")      # §9.4: structural, registered or not
        i = m["image_id"]
        im = self.images.get(i)
        if im is None:
            self.not_registered("IMAGE_DATA", i, f, p)
            return
        if im["state"] != "RECEIVING":
            p.append(f"IMAGE_DATA for image {i}, which is already complete")
            return
        if m["offset"] != len(im["data"]):
            p.append(f"chunk offset {m['offset']}, expected {len(im['data'])}")
        im["data"] += m["data"]
        if len(im["data"]) > im["esize"]:
            p.append(f"image data exceeds encoded_size ({len(im['data'])} > {im['esize']})")
            im["state"] = "AVAILABLE"
        elif len(im["data"]) == im["esize"]:
            self.complete(i, im, f.notes, p)

    def complete(self, i, im, notes, p):
        """Completion (§9.4.2 step 3), then the result of decoding (step 4)."""
        im["state"] = "AVAILABLE"
        data, codec = bytes(im["data"]), im["codec"]
        if codec == IMG.DEFLATE:
            bad = IMG.deflate_header_problems(data)
            p += [f"image {i}: {b}" for b in bad]
            if bad or not self.s.decode:
                if not bad:
                    notes.append(f"image {i} complete: AVAILABLE")
                return
            out, why = IMG.inflate_bounded(data, im["dsize"])
            if out is None:
                im["state"] = "FAILED"
                p.append(f"image {i}: DEFLATE decoding fails: {why}: "
                         "FAILED, the client answers DECODE_FAILED")
                return
            notes.append(f"decoded: {len(out)} bytes sha256={IMG.sha256(out)}")
            im["decoded"] = out
            p += self.pixel_problems(i, im)
        elif codec == IMG.JPEG:
            summary, bad = IMG.jpeg_structure(data, im["w"], im["h"])
            p += [f"image {i}: {b}" for b in bad]
            if summary is not None:
                notes.append(f"JPEG structure valid: {summary['nf']} component(s), {summary['colour']}")
        elif codec == IMG.RAW:
            im["decoded"] = data
            p += self.pixel_problems(i, im)
        if im["state"] == "AVAILABLE":
            notes.append(f"image {i} complete: AVAILABLE")

    def pixel_problems(self, image_id, im):
        """§4.2: zero padding, RGB555 bit 15, PAL8 indices within the palette, on the decoded
        form. Not checked when decoded_size differs from stride*height (already reported at REGISTER_IMAGE):
        the rows of such data have no defined layout."""
        out = []
        if not im["layout_ok"] or im["kind"] == "coverage":
            return out              # §9.9.1: mask padding is not checked; every value is valid
        fmt, w, data = im["fmt"], im["w"], im["decoded"]
        bpp = PIXEL_FORMATS[fmt][1] // 8
        stride = image_stride(w, fmt)
        for y in range(im["h"]):
            row = data[y * stride:(y + 1) * stride]
            if any(row[w * bpp:]):
                out.append(f"image {image_id}: padding not 0 in row {y}")
                break
        for y in range(im["h"]):
            row = data[y * stride:(y + 1) * stride]
            for x in range(w):
                if fmt == PAL8 and row[x] >= self.s.palette:
                    out.append(f"image {image_id}: PAL8 index {row[x]} at ({x},{y}) "
                               f"outside the {self.s.palette}-entry palette")
                    return out
                if fmt == RGB555 and row[2 * x + 1] & 0x80:
                    out.append(f"image {image_id}: RGB555 pixel ({x},{y}) has bit 15 set")
                    return out
        return out

    def on_free_image(self, f, m, p):
        i = m["image_id"]
        im = self.images.pop(i, None)
        if im is None:
            self.not_registered("FREE_IMAGE", i, f, p)
            return
        im["free"] = self.nframe
        if self.doc is not None and i in self.doc["refs_all"]:      # §10.5
            p.append(f"image {i} freed although the document being sent refers to it")
        elif self.doc is None and self.completed is not None and i in self.completed["refs_all"]:
            p.append(f"image {i} freed outside a document although the last document refers to it")
        # §10.5: a reference names an image registered and not freed; a free ends it, so a
        # later registration of the id (a violation) starts without references
        if self.doc is not None:
            self.doc["refs_all"].discard(i)
        if self.completed is not None:
            self.completed["refs_all"].discard(i)

    def on_object(self, f, m, p):
        d = self.doc
        if d is None:
            return
        d["objects"] += 1
        d["cost"] += document_cost(m)
        oid = m["object_id"]
        if oid == 0:
            p.append("object_id 0 is invalid")
        if oid in d["ids"]:
            p.append(f"object_id {oid} used twice")
        d["ids"].add(oid)
        if m["parent_id"] != 0 and m["parent_id"] not in d["layers"]:
            p.append(f"parent_id {m['parent_id']} is not a LAYER sent earlier")
        if m["header_flags"] & ~1:
            p.append("undefined header_flags set")
        if d["order"] is not None and m["paint_order"] < d["order"]:
            p.append(f"paint_order {m['paint_order']} < previous {d['order']}")
        d["order"] = m["paint_order"]
        for k in ("clip", "bounds", "dest"):
            r = m.get(k)
            if r is not None and (r[2] < 0 or r[3] < 0):
                p.append(f"{k} has negative size")
        getattr(self, "obj_" + NAMES[m["op"]].lower())(f, m, p)

    def obj_rect(self, f, m, p):
        if m["flags"] & ~1:
            p.append("undefined RECT flags set")
        if any(s not in BORDER_STYLES for _, s, _ in m["borders"]):
            p.append("unknown border style")

    def obj_text(self, f, m, p):
        font = self.fonts.get(m["font_id"])
        if font is None:
            p.append(f"font_id {m['font_id']} not defined in this session")
        if m["flags"] & ~3:
            p.append("undefined TEXT flags set")
        if m["char_count"] == 0:
            p.append("empty text run")
        if self.s.charset != UTF8 and m["char_count"] != len(m["text"]):
            p.append(f"char_count {m['char_count']} != byte_count {len(m['text'])} "
                     "in a single-byte charset")
        n = char_count(m["text"], self.s.charset)
        if self.s.charset == UTF8 and n is not None and n != m["char_count"]:
            p.append(f"char_count {m['char_count']} but the text has {n} characters")
        p += text_problems(m["text"], self.s.charset, "text")
        if m["advances"] is None:
            if F_IMPLICIT not in self.s.features:
                p.append("IMPLICIT used without the IMPLICIT_ADVANCES feature")
            if font is not None and font["strike"] == 0:
                p.append("IMPLICIT needs a matched strike with an advance table")
        elif m["flags"] & 2 and all(0 <= a <= 0xFFFF for a in m["advances"]):
            f.notes.append("note: WIDE although every advance fits ufx16 (SHOULD use ufx16)")

    def refer(self, i, im):
        self.doc["refs_all"].add(i)
        if im["codec"] != IMG.RAW:
            self.doc["refs"].add(i)

    def obj_draw_image(self, f, m, p):
        i = m["image_id"]
        im = self.images.get(i)
        if im is None:
            if i in self.refused:
                f.notes.append(f"note: image {i} was refused: the client draws \"Image cache full\"")
            else:
                p.append(f"image {i} is not registered: the client draws \"Image unavailable\"")
            return
        self.refer(i, im)
        if im["state"] == "FAILED":
            f.notes.append(f"note: image {i} is FAILED: the client draws \"Image decoding failed\"")
        if im["kind"] == "coverage":
            p.append(f"image {m['image_id']} is a mask: DRAW_IMAGE needs a pixel image")
            return
        if im["state"] == "RECEIVING":
            p.append(f"image {m['image_id']} drawn before all its data arrived")
        dw, dh = m["dest"][2], m["dest"][3]
        if F_STRETCH not in self.s.features and (dw != im["w"] * 64 or dh != im["h"] * 64):
            p.append("dest size differs from the image size without IMAGE_STRETCH")

    def obj_draw_mask(self, f, m, p):
        x, y, w, h = m["dest"]
        if not (-2**31 <= x + w < 2**31 and -2**31 <= y + h < 2**31):     # §9.9.3, §11.1
            p.append("dest ends outside the fx range")
        i = m["image_id"]
        im = self.images.get(i)
        if im is None:                 # §9.9.2: not an error for the client; nothing is drawn
            if i in self.history and i not in self.refused:     # §9.4.5, §10.5
                p.append(f"mask {i} was freed: the server must not refer to it (the client draws nothing)")
            else:
                f.notes.append(f"note: mask {i} not held: nothing drawn")
            return
        self.refer(m["image_id"], im)    # §10.5: a reference whatever the kind
        if im["kind"] != "coverage":
            p.append(f"image {m['image_id']} is a pixel image: DRAW_MASK needs a mask")
            return
        if im["state"] == "RECEIVING":
            p.append(f"mask {m['image_id']} drawn before all its data arrived")
        if im["state"] == "FAILED":
            f.notes.append(f"note: mask {m['image_id']} is FAILED: nothing drawn")
        if w != im["w"] * 64 or h != im["h"] * 64:
            p.append("dest size differs from the mask size (masks are never stretched)")

    def obj_image_placeholder(self, f, m, p):
        r = PLACEHOLDER_REASONS.get(m["reason"])
        if r is None:
            p.append(f"placeholder reason {m['reason']} is not defined")
        else:
            f.notes.append(f"note: the client draws \"{r[1]}\"")
        if m["dest"][2] <= 0 or m["dest"][3] <= 0:
            p.append("placeholder dest is empty")

    def obj_interactive_region(self, f, m, p):
        kind, action, flags, text = m["kind"], m["action"], m["flags"], m["text"]
        experimental = kind >= 0x80
        kname = REGION_KINDS.get(kind, f"kind {kind}")
        if kind not in REGION_KINDS and not experimental:
            p.append(f"region kind {kind} is {'invalid' if kind == 0 else 'reserved'}")
        if action not in REGION_ACTIONS:
            p.append(f"region action {action} is {'invalid' if action == 0 else 'reserved'}")
        elif kind in REGION_ACTION_OF and action != REGION_ACTION_OF[kind]:
            p.append(f"action {REGION_ACTIONS[action]} does not match kind {kname}")
        if kind in REGION_FLAGS and flags >> len(REGION_FLAGS[kind]):
            p.append(f"undefined {kname} region flags set")
        if len(text) > REGION_TEXT_MAX:
            p.append(f"text longer than {REGION_TEXT_MAX} bytes")
        elif kind == TEXT_INPUT:
            if flags & RF_PASSWORD and text:
                p.append("PASSWORD region with a value")
            else:
                p += entered_text_problems(text, self.s.charset, "value", bool(flags & RF_MULTILINE))
        elif kind in (BUTTON, CHECKBOX, SELECT) and text:
            p.append(f"text must be empty for {kname}")
        elif any(b > 0x7F or b < 0x20 for b in text):
            p.append("text is not printable ascii")
        if self.interacting():
            if m["target_node"] == 0:
                p.append("target_node 0 with INTERACTION")
        elif kind != LINK and (kind in REGION_KINDS or experimental):
            p.append(f"{kname} region without INTERACTION")
        if kind == TEXT_INPUT and not p:     # a faulty frame is not counted (§11.5)
            d = self.doc
            if d["values"] + len(text) > REGION_VALUES_MAX:
                p.append(f"TEXT_INPUT values of the document exceed {REGION_VALUES_MAX} bytes")
            else:
                d["values"] += len(text)

    def obj_layer(self, f, m, p):
        if m["parent_id"] != 0:
            p.append("LAYER must have parent_id 0")
        if m["mode"] not in LAYER_MODES:
            p.append(f"unknown layer mode {m['mode']}")
        elif m["mode"] == 1 and (m["sticky_top"] or m["limit_bottom"]):
            p.append("FIXED layer must have sticky_top = limit_bottom = 0")
        elif m["mode"] == 2 and F_STICKY not in self.s.features:
            p.append("STICKY layer without the STICKY_LAYERS feature")
        self.doc["layers"].add(m["object_id"])

    def obj_semantic_text(self, f, m, p):
        if F_SEMANTIC not in self.s.features:
            p.append("SEMANTIC_TEXT without the SEMANTIC_TEXT feature")
        if m["flags"] & ~1:
            p.append("undefined SEMANTIC_TEXT flags set")
        if m["visual_id"] and m["visual_id"] not in self.doc["ids"]:
            p.append(f"visual_id {m['visual_id']} is not an object sent earlier")
        p += text_problems(m["text"], self.s.charset, "text")

    def finish(self):
        return ["stream ends inside a document"] if self.doc is not None else []


def decode_preamble(data, s: Session):
    """Returns (info, end offset, problems, go_on)."""
    if len(data) < 8:
        return None, 0, ["truncated preamble"], False
    magic, major, minor, word = data[:4], data[4], data[5], struct.unpack("<H", data[6:8])[0]
    pre = {"magic": magic, "major": major, "minor": minor}
    if magic != MAGIC:
        return pre, 8, ["bad magic: the peer is not a Splitweb peer, connection closed"], False
    if s.direction == "c2s":
        pre["reserved"] = word
        problems = ["preamble reserved field is not 0"] if word else []
        if (major, minor) != VERSION:
            return pre, 8, problems + [f"version {major}.{minor} not supported: "
                                       "the server answers VERSION_UNSUPPORTED"], False
        return pre, 8, problems, True
    pre["status"] = word
    if word:
        if len(data) < 10:
            return pre, 8, ["truncated refusal reason"], False
        n = struct.unpack("<H", data[8:10])[0]
        pre["reason"] = data[10:10 + n]
        end = 10 + n
        problems = [] if word in PREAMBLE_STATUS else [f"unknown preamble status {word}"]
        if len(data) < end:
            problems.append("truncated refusal reason")
        elif len(data) > end:
            problems.append(f"{len(data) - end} bytes after a refusing preamble")
        return pre, end, problems, False
    if (major, minor) != VERSION:
        return pre, 8, [f"server accepted version {major}.{minor}, which this client did not offer"], False
    return pre, 8, [], True


def decode_stream(data: bytes, session: Session):
    """Decode a byte stream as received by one side. Returns (preamble, frames, problems)."""
    d = StreamDecoder(session)
    frames = d.feed(data)
    problems = d.finish()
    return d.pre, frames, problems


class StreamDecoder:
    """decode_stream, incrementally: feed() the bytes as they arrive and it returns the
    frames completed by them, decoded and checked; finish() at the end of the stream returns
    every problem found. Only the incomplete frame at the end of the input is kept (at most
    max_message bytes), so a stream of any length is checked in bounded memory as long as
    the caller does not keep the frames."""

    REFUSAL_MAX = 10 + 0xFFFF + 1    # a refusing preamble and one byte to see that more follow

    def __init__(self, session: Session):
        self.s = session
        self.buf = bytearray()       # unprocessed input; buf[0] is at stream offset self.base
        self.base = 0
        self.pre = None
        self.need_pre = session.preamble
        self.refused = False         # a refusing preamble: kept until finish()
        self.dropped = 0             # bytes not kept after a refusal
        self.checker = StreamChecker(session)
        self.problems = []
        self.failed = False          # a fatal error: nothing more is processed
        self.stopped = False         # the preamble or a frame ended the stream
        self.ignored = 0             # bytes received after it
        self.pre_ended = False       # the preamble ended the stream (no frames were checked)

    def feed(self, data) -> list:
        frames = []
        if self.stopped:
            self.ignored += len(data)
            return frames
        if self.refused:
            room = self.REFUSAL_MAX - len(self.buf)
            self.buf += data[:max(room, 0)]
            self.dropped += max(len(data) - max(room, 0), 0)
            return frames
        self.buf += data
        if self.need_pre:
            if len(self.buf) < 8:
                return frames
            if self.s.direction == "s2c" and struct.unpack_from("<H", self.buf, 6)[0]:
                self.refused = True
                del self.buf[self.REFUSAL_MAX:]
                return frames
            self.pre, end, problems, go_on = decode_preamble(bytes(self.buf[:8]), self.s)
            self.problems += problems
            self.need_pre = False
            if not go_on:
                self.stopped = self.pre_ended = True
                self.ignored = len(self.buf) - end
                self.buf.clear()
                return frames
            self.base = end
            del self.buf[:end]
        off, mv = 0, self.buf
        while True:
            if len(mv) - off < HEADER_SIZE:
                break
            length, op = struct.unpack_from("<IH", mv, off)
            at = self.base + off
            if HEADER_SIZE + length > self.s.max_message:
                self.problems.append(f"frame at offset {at} is {HEADER_SIZE + length} bytes, above "
                                     f"max_message {self.s.max_message}: MESSAGE_TOO_LARGE, connection closed")
                self.stopped = True
                break
            if len(mv) - off - HEADER_SIZE < length:
                break
            payload = bytes(mv[off + HEADER_SIZE:off + HEADER_SIZE + length])
            off += HEADER_SIZE + length
            f = Frame(at, op, length)
            f.charset = self.s.charset    # before a HELLO_ACK in this frame changes it
            frames.append(f)
            failed = None
            if op in UNIMPLEMENTED_OPS:
                name, feat = UNIMPLEMENTED_OPS[op]
                failed = f"{name} without the {FEATURES[feat]} feature: PROTOCOL_VIOLATION"
            elif op not in SCHEMAS:
                if op >= PLATFORM_OPS:
                    f.skipped = "skipped (platform-specific or experimental)"
                    if self.checker.closed:
                        f.problems.append("frame after a fatal error (the connection is closed)")
                    continue
                rr = reserved_op(op)
                f.skipped = f"rejected (reserved: {rr})" if rr else "rejected (not defined)"
                failed = "unknown message: UNSUPPORTED_MESSAGE"
            elif SCHEMAS[op][1] not in ("both", self.s.direction):
                failed = f"{NAMES[op]} is not valid in direction {self.s.direction}: PROTOCOL_VIOLATION"
            else:
                try:
                    f.msg, f.problems = decode_payload(op, payload)
                except ProtocolError as e:
                    failed = f"{e}: PROTOCOL_VIOLATION"
            if failed:
                f.problems.append(failed + ", connection closed")
                self.failed = self.stopped = True
                break
            self.checker.check(f)
        if self.stopped:
            self.ignored = len(mv) - off
            self.buf.clear()
        else:
            del self.buf[:off]
            self.base += off
        return frames

    def finish(self) -> list:
        """The problems of the whole stream (once: the decoder is not used afterwards)."""
        p = self.problems
        if self.need_pre:
            self.pre, _, problems, _ = decode_preamble(bytes(self.buf), self.s)
            p += problems
            if self.dropped:
                p.append(f"{self.dropped} further bytes after the refusing preamble were not kept")
            return p
        if not self.stopped and self.buf:
            if len(self.buf) < HEADER_SIZE:
                p.append(f"truncated frame header at offset {self.base}")
            else:
                length = struct.unpack_from("<I", self.buf, 0)[0]
                p.append(f"truncated frame at offset {self.base}: {length} bytes announced, "
                         f"{len(self.buf) - HEADER_SIZE} present")
        if self.failed and self.ignored:
            p.append(f"{self.ignored} bytes after the failure were not processed")
        if self.pre_ended:
            return p
        return p + self.checker.finish()


# ---------------------------------------------------------------- canonical description

def q(b: bytes, charset=None) -> str:
    r"""Quote a wire string canonically. charset None = ascii. Backslash and double quote
    are escaped; bytes that are controls, undefined or (in ascii) above 0x7f become \xNN;
    in utf-8, invalid bytes become \xNN and control characters \u{NNNN}."""
    out = []
    if charset == UTF8:
        s = b.decode("utf-8", errors="surrogateescape")
        for ch in s:
            c = ord(ch)
            if 0xDC80 <= c <= 0xDCFF:
                out.append(f"\\x{c - 0xDC00:02x}")
            elif ch in '\\"':
                out.append("\\" + ch)
            elif c < 0x20 or 0x7F <= c <= 0x9F:
                out.append(f"\\u{{{c:04x}}}")
            else:
                out.append(ch)
        return '"' + "".join(out) + '"'
    codec = CHARSETS[charset][1] if charset in CHARSETS else None
    undefined = CHARSETS[charset][2] if charset in CHARSETS else set()
    for byte in b:
        ch = chr(byte)
        if ch in '\\"':
            out.append("\\" + ch)
        elif byte < 0x20 or byte == 0x7F or byte in undefined or (codec is None and byte > 0x7F):
            out.append(f"\\x{byte:02x}")
        elif byte > 0x7F:
            out.append(codecs.decode(bytes([byte]), codec))
        else:
            out.append(ch)
    return '"' + "".join(out) + '"'


def fmt_list(xs):
    return "[" + ", ".join(xs) + "]"


def describe_tlv(e, msg_op):
    t, raw = e["type"], e["raw"]
    name = TLV_NAMES.get(t)
    head = f"  tlv {name or 'UNKNOWN'} (0x{t:04x}) len={len(raw)}"
    if name is None or "value" not in e:
        kind = "invalid" if t in (0, 0xFFFF) else range_kind(t, 0x6FFF)
        if name is not None:
            return [head + ": not decoded"]
        return [head + (f": {kind}, ignored" if kind in ("platform-specific", "experimental") else f": {kind}")]
    v, lines = e["value"], []

    def add(k, val):
        lines.append(f"    {k}: {val}")

    if t == T_VIEWPORT:
        add("size", f"{v['width']}x{v['height']}")
    elif t == T_PIXEL_FORMATS:
        add("formats", fmt_list(format_name(x) for x in v["formats"]))
    elif t == T_PALETTE:
        c = v["colors"]
        rgb = lambda x: "(%d,%d,%d)" % x
        add("colors", f"{len(c)} entries" + (f", [0]={rgb(c[0])} [{len(c) - 1}]={rgb(c[-1])}" if c else ""))
    elif t == T_CHARSETS:
        add("charsets", fmt_list(charset_name(x) for x in v["charsets"]))
    elif t == T_LIMITS:
        add("max_message", v["max_message"])
        add("document_budget", v["document_budget"] or "none")
        for k in LIMITS_FIELDS[2:]:
            add(k, v[k])
    elif t == T_FONT:
        add("face_id", v["face_id"])
        add("family", q(v["family"]))
        add("style", fmt_bits(v["style"], FONT_STYLE))
        add("flags", fmt_bits(v["flags"], ["SCALABLE"]))
        add("charset", charset_name(v["charset"]))
        for s in v["strikes"]:
            line = f"strike {s['size']}: ascent={fmt_fx(s['ascent'])} descent={fmt_fx(s['descent'])}"
            adv = s.get("advances")
            if s["table"] == 0:
                line += " advances=none"
            elif s["table"] == 1:
                line += f" advances=single-byte, {len(adv)} glyphs: " + " ".join(
                    f"0x{k:02x}={fmt_fx(a)}" for k, a in sorted(adv.items()))
            else:
                line += f" advances=sparse, {len(adv)} glyphs: " + " ".join(
                    f"U+{k:04X}={fmt_fx(a)}" for k, a in sorted(adv.items()))
            lines.append("    " + line)
    elif t == T_PEER_INFO:
        add("name", q(v["name"]))
        add("platform", q(v["platform"]))
    elif t == T_FEATURES:
        add("features", fmt_list(feature_name(x) for x in v["features"]))
    return [head] + lines


def describe_text(m, charset):
    lines = [f"  flags: {fmt_bits(m['flags'], TEXT_FLAGS)}",
             f"  char_count: {m['char_count']}",
             f"  text: {q(m['text'], charset)}"]
    adv = m["advances"]
    if adv is None:
        lines.append("  advances: implicit")
        return lines
    lines.append("  advances: " + fmt_list(fmt_fx(a) for a in adv))
    # §2.4: origins accumulate in fx, then each edge is rounded
    o, xs = m["x"], [fx_round(m["x"])]
    for a in adv:
        o += a
        xs.append(fx_round(o))
    lines.append(f"  device: x={xs[0]} y={fx_round(m['baseline'])} dx="
                 + fmt_list(str(b - a) for a, b in zip(xs, xs[1:])))
    return lines


def describe_fields(m: dict, charset: int):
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
        if ftype == "fx":
            add(fname, fmt_fx(v))
        elif ftype == "bstr8a" or ftype == "bstr16a":
            add(fname, q(v))
        elif ftype == "bstr16r":
            add(fname, q(v, charset) if m["kind"] == TEXT_INPUT else q(v))
        elif ftype == "bstr16c":
            add(fname, q(v, charset))
        elif ftype == "optclip":
            add("clip", "none" if v is None else fmt_rect(v))
        elif ftype == "color":
            if op == RECT and fname == "fill":
                add("fill", fmt_color(v) if m["flags"] & 1 else "none")
            else:
                add(fname, fmt_color(v))
        elif ftype == "fxrect":
            add(fname, fmt_rect(v))
        elif ftype == "borders":
            for side, (w, s, c) in zip(("top", "right", "bottom", "left"), v):
                add(f"border_{side}", "none" if w == 0 or s == 0 else
                    f"{fmt_fx(w)} {BORDER_STYLES.get(s, f'style{s}')} {fmt_color(c)}")
        elif ftype == "text":
            lines += describe_text(m, charset)
        elif ftype == "tlvs":
            for e in v:
                lines += describe_tlv(e, op)
        elif ftype == "rest":
            hx = " ".join(f"{b:02x}" for b in v[:16]) + (" ..." if len(v) > 16 else "")
            add(fname, f"{len(v)} bytes: {hx}" if v else "0 bytes")
        elif op in (ERROR, CLIENT_ERROR) and fname == "code":
            add(fname, f"{ERROR_CODES[v][0] if v in ERROR_CODES else 'UNKNOWN'} ({v})")
        elif op in (ERROR, CLIENT_ERROR) and fname == "fatal":
            add(fname, "yes" if v else "no")
        elif fname == "charset":
            add(fname, charset_name(v))
        elif fname in ("format", "pixel_format"):
            add(fname, format_name(v))
        elif op == INTERACTIVE_REGION and fname == "kind":
            add(fname, REGION_KINDS.get(v, f"RESERVED({v})" if v else "INVALID(0)"))
        elif op == INTERACTIVE_REGION and fname == "action":
            add(fname, REGION_ACTIONS.get(v, f"RESERVED({v})" if v else "INVALID(0)"))
        elif op == INTERACTIVE_REGION and fname == "flags":
            add(fname, fmt_bits_all(v, REGION_FLAGS.get(m["kind"], [])))
        elif op == CLICK and fname == "flags":
            add(fname, fmt_bits_all(v, []))
        elif op == INPUT_TEXT and fname == "flags":
            add(fname, fmt_bits_all(v, ["SUBMIT"]))
        elif op == INTERACTION_RESULT and fname == "outcome":
            add(fname, OUTCOMES.get(v, f"RESERVED({v})"))
        elif op == INTERACTION_RESULT and fname == "flags":
            add(fname, fmt_bits_all(v, ["NOT_SUBMITTED"]))
        elif op == REGISTER_IMAGE and fname == "codec":
            add(fname, IMG.codec_name(v))
        elif op == IMAGE_PLACEHOLDER and fname == "reason":
            add(fname, PLACEHOLDER_REASONS[v][0] if v in PLACEHOLDER_REASONS
                else (f"RESERVED({v})" if v else "INVALID(0)"))
        elif op == LAYER and fname == "mode":
            add(fname, LAYER_MODES.get(v, f"UNKNOWN({v})"))
        elif op == DEFINE_FONT and fname == "decoration":
            add(fname, fmt_bits(v, DECORATION))
        elif op == DEFINE_FONT and fname == "strike":
            add(fname, v or "scalable")
        elif op == BEGIN_DOCUMENT and fname == "flags":
            add(fname, fmt_bits_all(v, DOC_FLAGS))
        elif op == SEMANTIC_TEXT and fname == "flags":
            add(fname, fmt_bits(v, ["LOSSY"]))
        elif op == CLICK and fname == "button":
            add(fname, "primary" if v == 0 else str(v))
        elif op == DOWNLOAD_OFFER and fname == "flags":
            add(fname, fmt_bits(v, ["SIZE_KNOWN"]))
        elif op == DOWNLOAD_END and fname == "status":
            add(fname, DL_STATUS.get(v, f"RESERVED({v}), handled as FAILED"))
        elif op == SCROLL_TO and fname == "reason":
            add(fname, SCROLL_REASONS.get(v, f"RESERVED({v})"))
        elif op == SCROLL_TO and fname == "flags":
            add(fname, fmt_bits(v, ["URL_ONLY"]))
        elif op == DOWNLOAD_CANCEL and fname == "reason":
            add(fname, DL_REASONS.get(v, f"RESERVED({v}), handled as OTHER" if v else "INVALID(0)"))
        else:
            add(fname, str(v))
    return lines


def describe_stream(data: bytes, session: Session) -> str:
    pre, frames, problems = decode_stream(data, session)
    out = [f"stream {session.direction}, {len(data)} bytes"]
    nprob = len(problems)
    if pre is not None:
        line = f"PREAMBLE magic={q(pre['magic'])} version={pre['major']}.{pre['minor']}"
        if "status" in pre:
            line += f" status={PREAMBLE_STATUS.get(pre['status'], pre['status'])}"
        out.append(line)
        if "reason" in pre:
            out.append(f"  reason: {q(pre['reason'])}")
    for i, f in enumerate(frames, 1):
        name = NAMES.get(f.op, "UNKNOWN")
        out.append(f"#{i} {name} op=0x{f.op:04x} len={f.length}")
        if f.skipped:
            out.append(f"  {f.skipped}")
        if f.msg is not None:
            out += describe_fields(f.msg, f.charset if f.charset is not None else session.charset)
            if f.op in OBJECT_OPS:
                out.append(f"  cost: {document_cost(f.msg)}")
        for n in f.notes:
            out.append(f"  {n}")
        for pr in f.problems:
            out.append(f"  !! {pr}")
        nprob += len(f.problems)
    for pr in problems:
        out.append(f"!! {pr}")
    out.append(f"-- {len(frames)} frames, {nprob} problems")
    return "\n".join(out) + "\n"
