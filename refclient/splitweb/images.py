"""Image codecs of protocol 0.4 (PROTOCOL.md §4.4-§4.6): structural validation at completion
and bounded DEFLATE decoding. Python reference, written from the specification and
independent of libsplitweb.
"""
import hashlib
import zlib

RAW, DEFLATE, JPEG = 0, 1, 2
CODECS = {RAW: "RAW", DEFLATE: "DEFLATE", JPEG: "JPEG"}
DEFLATE_MIN_SIZE = 7            # §9.4.2
JPEG_MIN_SIZE = 136             # §9.4.2: the shortest stream §4.6.1 allows
JPEG_MAX_WIDTH = 4096           # §4.4
INFLATE_INPUT_CHUNK = 65536     # input fed per step; output is bounded separately


def codec_name(c):
    if c in CODECS:
        return CODECS[c]
    if 0x70 <= c <= 0x7F:
        return f"PLATFORM({c})"
    if 0x80 <= c <= 0xFE:
        return f"EXPERIMENTAL({c})"
    return f"RESERVED({c})"


# ---------------------------------------------------------------- DEFLATE (§4.5)

def deflate_header_problems(data: bytes):
    """The completion check of §4.5: the two zlib header bytes."""
    if len(data) < 2:
        return ["zlib header missing"]
    cmf, flg = data[0], data[1]
    out = []
    if cmf & 0x0F != 8:
        out.append(f"zlib CM is {cmf & 0x0F}, not 8")
    if cmf >> 4 > 7:
        out.append(f"zlib CINFO is {cmf >> 4}, above 7")
    if (cmf * 256 + flg) % 31:
        out.append("zlib FCHECK does not make the header a multiple of 31")
    if flg & 0x20:
        out.append("zlib FDICT is set")
    return out


def inflate_bounded(data: bytes, decoded_size: int):
    """Decode a zlib stream whose output must be exactly decoded_size bytes (§4.5).

    The output space handed to the decompressor is never more than the remaining part of
    the decoded form plus one byte (the byte that proves an overrun), so no stream can make
    this function produce more than decoded_size + 1 bytes. Returns (data, None) or
    (None, reason)."""
    d = zlib.decompressobj(15)
    out = bytearray()
    pending = memoryview(data)
    pos = 0
    try:
        while not d.eof:
            if not d.unconsumed_tail:
                if pos >= len(pending):
                    return None, "the stream is truncated (no end of stream)"
                chunk = bytes(pending[pos:pos + INFLATE_INPUT_CHUNK])
                pos += len(chunk)
            else:
                chunk = d.unconsumed_tail
            room = decoded_size - len(out)
            piece = d.decompress(chunk, room + 1)
            out += piece
            if len(out) > decoded_size:
                return None, f"the output exceeds decoded_size {decoded_size}"
    except zlib.error as e:      # the §4.5 conditions, not the library's wording
        return None, ("the Adler-32 does not match" if "data check" in str(e)
                      else "the data is invalid")
    if d.unused_data or pos < len(pending):
        return None, "bytes follow the end of the stream"
    if len(out) != decoded_size:
        return None, f"the stream ends after {len(out)} of {decoded_size} bytes"
    return bytes(out), None


def sha256(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


# ---------------------------------------------------------------- JPEG (§4.6.1)

SAMPLING = {(1, 1): "4:4:4", (2, 1): "4:2:2", (2, 2): "4:2:0"}


def _dqt(seg, qt, p):
    i = 0
    while i < len(seg):
        pq, tq = seg[i] >> 4, seg[i] & 15
        i += 1
        if pq != 0:
            p.append(f"DQT precision Pq={pq} (only 8-bit tables)")
            return
        if tq > 3:
            p.append(f"DQT table id {tq} above 3")
            return
        vals = seg[i:i + 64]
        if len(vals) < 64:
            p.append("DQT table shorter than 64 values")
            return
        if 0 in vals:
            p.append(f"DQT table {tq} has a zero value")
        qt.add(tq)
        i += 64


def _dht(seg, ht, p):
    i = 0
    while i < len(seg):
        tc, th = seg[i] >> 4, seg[i] & 15
        i += 1
        if tc > 1 or th > 1:
            p.append(f"DHT class/id {tc}/{th} (baseline allows 0-1/0-1)")
            return
        counts = seg[i:i + 16]
        if len(counts) < 16:
            p.append("DHT counts truncated")
            return
        i += 16
        total = sum(counts)
        if total == 0 or total > 256:
            p.append(f"DHT table {tc}/{th} has {total} codes")
            return
        syms = seg[i:i + total]
        if len(syms) < total:
            p.append("DHT symbols truncated")
            return
        i += total
        kraft = sum(c * (1 << (16 - n)) for n, c in enumerate(counts, 1))
        if kraft >= 1 << 16:   # = 1: the code is complete, so one code is all 1-bits
            p.append(f"DHT table {tc}/{th} is not a valid prefix code"
                     + (" (over-subscribed)" if kraft > 1 << 16 else " (has an all-ones code)"))
        if tc == 0 and any(s > 11 for s in syms):
            p.append(f"DHT DC table {th} has a symbol above 11")
        ht.add((tc, th))


def jpeg_structure(data: bytes, width: int, height: int):
    """Walk a JPEG stream by §4.6.1 without entropy decoding. Returns (summary, problems);
    the summary is None when the stream is unusable."""
    p = []
    n = len(data)
    if data[:2] != b"\xff\xd8":
        return None, ["JPEG does not start with SOI"]
    qt, ht = set(), set()
    sof = None
    pos = 2
    while True:
        if pos + 2 > n:
            p.append("JPEG ends before SOS")
            return None, p
        if data[pos] != 0xFF:
            p.append(f"JPEG: no marker at offset {pos}")
            return None, p
        m = data[pos + 1]
        if m in (0xD8, 0xD9) or m == 0xFF or 0xD0 <= m <= 0xD7 or m == 0x01:
            p.append(f"JPEG marker FF{m:02X} before SOS is not allowed")
            return None, p
        if pos + 4 > n:
            p.append(f"JPEG segment FF{m:02X} truncated")
            return None, p
        length = data[pos + 2] << 8 | data[pos + 3]
        if length < 2:
            p.append(f"JPEG segment FF{m:02X} has an invalid length {length}")
            return None, p
        if pos + 2 + length > n:
            p.append(f"JPEG segment FF{m:02X} length {length} runs past the end")
            return None, p
        seg = data[pos + 4:pos + 2 + length]
        nxt = pos + 2 + length
        if 0xE0 <= m <= 0xEF or m == 0xFE:
            pass                                  # APPn, COM: skipped, never interpreted
        elif m == 0xDB:
            _dqt(seg, qt, p)
        elif m == 0xC4:
            _dht(seg, ht, p)
        elif m == 0xC0:
            if sof is not None:
                p.append("second SOF0")
                return None, p
            if len(seg) < 6:
                p.append("SOF0 truncated")
                return None, p
            prec, y, x, nf = seg[0], seg[1] << 8 | seg[2], seg[3] << 8 | seg[4], seg[5]
            if prec != 8:
                p.append(f"SOF0 precision {prec}, not 8")
            if (x, y) != (width, height):
                p.append(f"SOF0 size {x}x{y} differs from REGISTER_IMAGE {width}x{height}")
            if nf not in (1, 3):
                p.append(f"SOF0 has {nf} components (1 or 3 allowed)")
                return None, p
            if len(seg) != 6 + 3 * nf:
                p.append("SOF0 length does not match its components")
                return None, p
            comps = [(seg[6 + 3 * k], seg[7 + 3 * k] >> 4, seg[7 + 3 * k] & 15, seg[8 + 3 * k])
                     for k in range(nf)]
            if len({c[0] for c in comps}) != nf:
                p.append("SOF0 component ids are not distinct")
            if nf == 1 and (comps[0][1], comps[0][2]) != (1, 1):
                p.append("grey SOF0 sampling is not 1x1")
            if nf == 3:
                if (comps[0][1], comps[0][2]) not in SAMPLING:
                    p.append(f"SOF0 luma sampling {comps[0][1]}x{comps[0][2]} not allowed")
                if any((c[1], c[2]) != (1, 1) for c in comps[1:]):
                    p.append("SOF0 chroma sampling is not 1x1")
            for c in comps:
                if c[3] not in qt:
                    p.append(f"SOF0 component {c[0]} refers to undefined quantization table {c[3]}")
            # §4.6.3: the colour model follows Nf alone, whatever APPn segments say
            sof = {"nf": nf, "ids": [c[0] for c in comps],
                   "colour": "grey" if nf == 1 else
                   "YCbCr " + SAMPLING.get((comps[0][1], comps[0][2]), "?")}
        elif m == 0xDA:
            if sof is None:
                p.append("SOS before SOF0")
                return None, p
            ns = seg[0] if seg else 0
            if len(seg) != 1 + 2 * ns + 3:
                p.append("SOS length does not match its components")
                return None, p
            cs = [(seg[1 + 2 * k], seg[2 + 2 * k] >> 4, seg[2 + 2 * k] & 15) for k in range(ns)]
            if [c[0] for c in cs] != sof["ids"]:
                p.append("SOS components differ from SOF0 (all, in SOF0 order)")
            for _, td, ta in cs:
                if td > 1 or ta > 1:
                    p.append(f"SOS table selectors {td}/{ta} above 1")
                if (0, td) not in ht:
                    p.append(f"SOS refers to undefined DC table {td}")
                if (1, ta) not in ht:
                    p.append(f"SOS refers to undefined AC table {ta}")
            ss, se, ahal = seg[1 + 2 * ns], seg[2 + 2 * ns], seg[3 + 2 * ns]
            if (ss, se, ahal) != (0, 63, 0):
                p.append(f"SOS Ss={ss} Se={se} Ah/Al={ahal:02x} (baseline: 0, 63, 0)")
            p += _entropy(data, nxt)
            return (None if p else sof), p
        else:
            what = {0xDD: "DRI", 0xDC: "DNL", 0xDE: "DHP", 0xDF: "EXP", 0xC8: "JPG"}.get(m)
            if what is None and 0xC1 <= m <= 0xCF:
                what = f"SOF{m - 0xC0}" if m not in (0xC4, 0xC8, 0xCC) else ("DAC" if m == 0xCC else None)
            p.append(f"JPEG {what or f'marker FF{m:02X}'} is not allowed")
            return None, p
        pos = nxt


def _entropy(data, i):
    """Rule 4: from SOS to the final EOI, FF only as FF 00, a fill run only before EOI."""
    n = len(data)
    while i < n:
        b = data.find(b"\xff", i)
        if b < 0 or b + 1 >= n:
            return ["JPEG has no EOI after the entropy-coded data"]
        nx = data[b + 1]
        if nx == 0x00:
            i = b + 2
            continue
        j = b
        while j < n and data[j] == 0xFF:
            j += 1
        if j < n and data[j] == 0xD9:
            return [] if j == n - 1 else ["JPEG has bytes after EOI"]
        if j >= n:
            return ["JPEG has no EOI after the entropy-coded data"]
        m = data[j]
        if 0xD0 <= m <= 0xD7:
            return [f"JPEG restart marker RST{m - 0xD0} is not allowed"]
        if j > b + 1:
            return ["JPEG fill bytes not followed by EOI"]
        return [f"JPEG marker FF{m:02X} after SOS is not allowed"]
    return ["JPEG has no EOI after the entropy-coded data"]
