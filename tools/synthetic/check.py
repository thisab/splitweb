"""Host check of the synthetic server: a scripted client, and the reference checker.

Usage:
  python3 tools/synthetic/check.py [--host 127.0.0.1] [--port 8091] [--format rgb555]
         [--max-message N] [--image-budget N] [--decode-reserve N] [--max-encoded N]
         [--max-decoded N] [--max-images N] [--document-budget N] [--viewport WxH]
         [--no-sticky] [--no-stretch] [--no-deflate] [--no-jpeg] [--no-masks] [--faces 1,2,...]
         [--no-downloads] [--no-scroll] [--credit N] [--max-size N] [--record FILE] ACTION...

Actions: go:URL, back, resize:WxH, click:X,Y[,LAYER] (document coordinates, pixels;
without LAYER, the layer of the last interactive region of the document shown that
contains the point, edges rounded to device pixels as libsplitweb does; a point in no
region is not sent. This is the client's hit test only for documents whose regions are
in one layer: it does not apply the paint order of layers or the opaque records that hide
lower regions (PROTOCOL.md 9.6; sw_hit_test)),
ping:TOKEN, forward, reload, stop, wait:SECONDS (read what arrives
meanwhile), report:CODE,SUBJECT (a non-fatal CLIENT_ERROR; SUBJECT a number, "last" for
the highest image id registered so far, "drawnN" for the image of the Nth DRAW_IMAGE of
the last document (from 1; not sent if there is none), or "rev" for the last revision; it
waits for nothing),
and dl:URL[,MODE] which navigates to a download address and answers the offer:
MODE accept (default; credit after every frame, as for data written), reject, ignore
(leave the offer unanswered), cancel@N
(cancel after N bytes), stall@N (stop granting credit after N bytes, then cancel), or
hold@N (stop granting credit after N bytes and keep the download open, as a client whose
writes lag; dlcancel ends it).
With --interaction (feature 13; it also offers SCROLL_POSITION) the regions of each document
are listed (target_node, kind, flags, and for a text field the length and CRC-32 of its value,
never the value), and three more actions exist, each of which waits for INTERACTION_RESULT:
iclick:X,Y[@SY] clicks the topmost region at that document point with the scroll position SY
(pixels, default 0); ckind:KIND#N[@SY] clicks the centre of the Nth region (from 1, in the
order received) of KIND (link, button, text, checkbox); type:N[@REV]=TEXT[!] sends INPUT_TEXT
for the Nth text field with TEXT (\\n becomes CR LF; x*N is N letters x), SUBMIT with a final
"!", and the revision REV (a number, or "prev" for the document before the last; default the
last). iclick and type written with a leading "_" send without waiting (a second interaction
before the result is a violation the server ends the session for).
After go, back, forward, reload, resize and click the client waits for END_DOCUMENT,
ERROR or a SCROLL_TO FRAGMENT (the answer to a fragment of the document shown, when
SCROLL_POSITION is enabled; --no-scroll does not offer it); after dl for DOWNLOAD_END or
ERROR. Each SCROLL_TO is printed with what the reference says about it and the position
a client of the declared viewport scrolls to (clamped, device pixels). stop waits for nothing, and so does any action
written with a leading "_" (_forward, for a message the server must ignore: follow it with
ping or wait to see that nothing arrives). _dl starts a download without waiting for its
end, so that documents can be requested while it runs; dlend then waits for that end
(at once if it has already ended), and dlcancel cancels it as the user does (reason USER)
and waits for its end (nothing is sent if no download is running; _dlcancel does not wait).

The client sends its preamble (protocol 0.4) and HELLO at once, without waiting for the
server's preamble (PROTOCOL.md 6.4). A refusal (status 1 or 2) is printed with its reason
and ends the check with exit status 2.

The server-to-client stream is checked as it arrives by the reference decoder against the
declared capabilities (refclient/splitweb/protocol.py, StreamDecoder), including the image
rules of PROTOCOL.md 9.4, 9.10 and 10.5 (U <= A - max(R, D), checked at each END_DOCUMENT).
After each document a line "images:" lists what it registered, freed and drew as
placeholders. Download data is
also checked here (offsets, credit, totals, and the synthetic content byte for byte), its
CRC-32 computed, and then discarded: memory does not depend on the length of a download.
The first 30 problems are printed, and the exit status is 1 if there is any.
"""
import argparse
import socket
import time
import zlib
import sys
from collections import deque
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient"))
from splitweb import protocol as P  # noqa: E402
from splitweb import images as IMG  # noqa: E402
from splitweb.palette import standin_palette  # noqa: E402

FMT = {"pal8": 1, "rgb555": 2, "rgb565": 3, "rgb888": 4}

# The content of every synthetic download, written again here rather than imported from
# server.py so that the check is independent of the server: byte i depends on i and on
# i >> 16 (built from a 64 KiB block and a translation table per 64 KiB).
_BASE = bytes(((i * 7 + 1) ^ (i >> 8)) & 0xFF for i in range(65536))
_SHIFT = [bytes((b + 5 * k) & 0xFF for b in range(256)) for k in range(256)]


def content(offset, n):
    """n bytes of a synthetic download from offset."""
    out = []
    while n > 0:
        k = min(n, 0x10000 - (offset & 0xFFFF))
        i = offset & 0xFFFF
        out.append(_BASE[i:i + k].translate(_SHIFT[(offset >> 16) & 0xFF]))
        offset, n = offset + k, n - k
    return b"".join(out)


class Closed(Exception):
    pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8091)
    ap.add_argument("--format", choices=FMT, default="rgb555")
    ap.add_argument("--max-message", type=int, default=65536)
    ap.add_argument("--image-budget", type=int, default=3 << 20)
    ap.add_argument("--decode-reserve", type=int, default=1 << 20)
    ap.add_argument("--max-encoded", type=int, help="default: image budget - decode reserve")
    ap.add_argument("--max-decoded", type=int, help="default: image budget")
    ap.add_argument("--max-images", type=int, default=1024)
    ap.add_argument("--no-deflate", action="store_true", help="do not offer IMAGE_DEFLATE")
    ap.add_argument("--no-jpeg", action="store_true", help="do not offer IMAGE_JPEG")
    ap.add_argument("--no-masks", action="store_true", help="do not offer MASKS and MASKS_2BPP")
    ap.add_argument("--document-budget", type=int, default=0)
    ap.add_argument("--viewport", default="640x400")
    ap.add_argument("--no-sticky", action="store_true")
    ap.add_argument("--no-stretch", action="store_true")
    ap.add_argument("--faces", default=",".join(str(i) for i in range(1, 13)))
    ap.add_argument("--no-downloads", action="store_true")
    ap.add_argument("--no-scroll", action="store_true", help="do not offer SCROLL_POSITION")
    ap.add_argument("--credit", type=int, default=16384, help="initial download credit")
    ap.add_argument("--max-size", type=int, default=P.U64_MAX)
    ap.add_argument("--interaction", action="store_true", help="offer INTERACTION (13) and SCROLL_POSITION")
    ap.add_argument("--record", metavar="FILE",
                    help="write every byte the server sends, its preamble first, to FILE (for decoder replays)")
    ap.add_argument("actions", nargs="+")
    a = ap.parse_args()
    vw, vh = (int(x) for x in a.viewport.split("x"))
    fmt = FMT[a.format]
    faces = [int(x) for x in a.faces.split(",") if x]
    feats = [f for f, off in ((P.F_STICKY, a.no_sticky), (P.F_STRETCH, a.no_stretch),
                              (P.F_DOWNLOADS, a.no_downloads), (P.F_SCROLL, a.no_scroll),
                              (P.F_MASKS, a.no_masks), (P.F_MASKS_2BPP, a.no_masks),
                              (P.F_DEFLATE, a.no_deflate), (P.F_JPEG, a.no_jpeg)) if not off]
    if a.interaction:
        feats = sorted(set(feats) | {P.F_SCROLL, P.F_INTERACTION})
    if a.max_encoded is None:
        a.max_encoded = max(0, a.image_budget - a.decode_reserve)
    if a.max_decoded is None:
        a.max_decoded = a.image_budget
    lim = {"max_message": a.max_message, "document_budget": a.document_budget,
           "max_images": a.max_images, "image_budget": a.image_budget,
           "decode_reserve": a.decode_reserve, "max_encoded": a.max_encoded,
           "max_decoded": a.max_decoded}
    tl = [P.encode_tlv(P.T_VIEWPORT, {"width": vw, "height": vh}),
          P.encode_tlv(P.T_PIXEL_FORMATS, {"formats": [fmt]}),
          P.encode_tlv(P.T_CHARSETS, {"charsets": [1]}),
          P.encode_tlv(P.T_LIMITS, lim)]
    if fmt == 1:
        tl.append(P.encode_tlv(P.T_PALETTE, {"colors": standin_palette()}))
    for f in faces:
        fam = (b"Arial", b"Times New Roman", b"Courier New")[(f - 1) // 4]
        tl.append(P.encode_tlv(P.T_FONT, {"face_id": f, "style": (f - 1) % 4, "flags": 1, "charset": 1,
                                          "family": fam, "strikes": []}))

    s = socket.create_connection((a.host, a.port), timeout=30)
    tl.append(P.encode_tlv(P.T_FEATURES, {"features": feats}))
    s.sendall(P.client_preamble() + P.encode_frame({"op": P.HELLO, "tlvs": tl}))
    pre = b""
    while len(pre) < 8:
        b = s.recv(8 - len(pre))
        if not b:
            raise SystemExit("connection closed by the server")
        pre += b
    if pre[:4] != P.MAGIC:
        raise SystemExit(f"not a Splitweb server: {pre!r}")
    if pre[6] or pre[7]:
        reason = b""
        try:
            while True:
                b = s.recv(4096)
                if not b:
                    break
                reason += b
        except OSError:
            pass
        n = int.from_bytes(reason[:2], "little")
        print(f"server refused (status {pre[6] | pre[7] << 8}, version {pre[4]}.{pre[5]}): "
              f"{reason[2:2 + n].decode('ascii', 'replace')}")
        raise SystemExit(2)
    if (pre[4], pre[5]) != P.VERSION:
        raise SystemExit(f"server accepted {pre[4]}.{pre[5]}, which this client did not offer")
    print(f"protocol {pre[4]}.{pre[5]}")

    # Everything the server sends is decoded and checked as it arrives by the reference
    # (StreamDecoder); each frame is dropped once handled, so memory does not grow with the
    # length of the session or of a download.
    sess = P.Session("s2c", preamble=True, max_message=a.max_message, image_budget=a.image_budget,
                     decode_reserve=a.decode_reserve, max_encoded=a.max_encoded,
                     max_decoded=a.max_decoded, max_images=a.max_images,
                     document_budget=a.document_budget, palette=256,
                     faces={f: (True, {}) for f in faces}, viewport=(vw, vh), offered=feats)
    dec = P.StreamDecoder(sess)
    record = open(a.record, "wb") if a.record else None
    if record:
        record.write(pre)
    pending = deque(dec.feed(pre))
    count = {"bytes": len(pre), "frames": 0, "problems": 0}
    shown = []
    revision = 0
    images = {"registered": [], "freed": [], "placeholders": [], "highest": 0, "drawn": [], "shown": []}
    regions = []        # (bounds, parent) of the INTERACTIVE_REGIONs of the document received
    full = []           # the INTERACTIVE_REGION messages of the document received
    revisions = []      # revisions of the documents received
    seq = [0]

    def problem(text):
        count["problems"] += 1
        if len(shown) < 30:
            shown.append(text)

    dl = {}            # the current download: id, mode, limit, size, received, crc, state
    mode = {"mode": "accept", "limit": None}

    def grant(i, n):
        sess.credit[i] = sess.credit.get(i, 0) + n      # before the data it allows can arrive

    def on_download(op, m):
        i = m["download_id"]
        if op == P.DOWNLOAD_OFFER:
            dl.clear()
            dl.update(id=i, received=0, crc=0, t0=time.monotonic(), state="offered",
                      size=m["size"] if m["flags"] & 1 else None, **mode)
            print(f"  offer {i}: {m['filename']!r}, " + (f"{m['size']} bytes" if m["flags"] & 1 else "size unknown"))
            if dl["mode"] == "ignore":
                return                       # unanswered: the offer expires
            if dl["mode"] == "reject":
                s.sendall(P.encode_frame({"op": P.DOWNLOAD_CANCEL, "download_id": i, "reason": 1, "reserved": 0}))
                dl["state"] = "cancelling"
            else:
                sess.max_size[i] = a.max_size
                grant(i, a.credit)
                s.sendall(P.encode_frame({"op": P.DOWNLOAD_ACCEPT, "download_id": i, "credit": a.credit,
                                          "max_size": a.max_size}))
                dl["state"] = "active"
            return
        if dl.get("id") != i:
            problem(f"{P.NAMES[op]} for download {i}, which was not offered")
            return
        if op == P.DOWNLOAD_DATA:
            data, off = m["data"], m["offset"]
            n = len(data)
            if off != dl["received"]:
                problem(f"download {i}: offset {off}, expected {dl['received']}")
            if off + n > sess.credit.get(i, 0):
                problem(f"download {i}: {off + n} bytes sent, {sess.credit.get(i, 0)} granted")
            if data != content(off, n):
                problem(f"download {i}: {n} bytes at offset {off} differ from the synthetic content")
            dl["received"] = off + n
            dl["crc"] = zlib.crc32(data, dl["crc"])
            if dl["state"] != "active":
                return                       # cancelling: discarded
            lim = dl.get("limit")
            if lim is not None and dl["received"] >= lim:
                if dl["mode"] == "cancel":
                    s.sendall(P.encode_frame({"op": P.DOWNLOAD_CANCEL, "download_id": i, "reason": 2,
                                              "reserved": 0}))
                    dl["state"] = "cancelling"
                    return
                if dl["mode"] in ("stall", "hold"):
                    return                   # no more credit: the server must stop
            grant(i, n)                      # as a client does once the bytes are written
            s.sendall(P.encode_frame({"op": P.DOWNLOAD_CREDIT, "download_id": i, "credit": n}))
            return
        t = time.monotonic() - dl["t0"]
        rate = f", {dl['received'] / t / 1024:.0f} KiB/s" if t > 0 else ""
        st = P.DL_STATUS.get(m["status"], m["status"])
        print(f"  end {i}: {st}, total {m['total']}, received {dl['received']}, "
              f"CRC-32 {dl['crc']:08x}, {t:.1f} s{rate}" + (f": {m['message'].decode()}" if m["message"] else ""))
        if m["total"] != dl["received"]:
            problem(f"download {i}: total {m['total']}, {dl['received']} bytes received")
        if dl.get("user_cancel") and m["status"] not in (0, 1):   # complete: crossed the cancel
            problem(f"download {i}: cancelled by the user, ended with status {st}")
        if m["status"] == 0 and dl["size"] is not None and m["total"] != dl["size"]:
            problem(f"download {i}: complete at {m['total']} bytes, {dl['size']} announced")
        dl.clear()

    deadline = None

    def frames_until(stop):
        nonlocal revision
        while True:
            while not pending:
                if deadline:
                    left = deadline - time.monotonic()
                    if left <= 0:
                        return None
                    s.settimeout(max(0.01, left))
                try:
                    b = s.recv(65536)
                except socket.timeout:
                    if deadline:
                        return None
                    raise Closed("nothing received for 30 s")
                finally:
                    s.settimeout(30)
                if not b:
                    raise Closed("connection closed by the server")
                count["bytes"] += len(b)
                if record:
                    record.write(b)
                    record.flush()
                pending.extend(dec.feed(b))
            f = pending.popleft()
            count["frames"] += 1
            for p in f.problems:
                problem(f"frame at {f.offset} ({P.NAMES.get(f.op, hex(f.op))}): {p}")
            op, msg = f.op, f.msg
            if msg is None:
                continue
            if op == P.PING:
                s.sendall(P.encode_frame({"op": P.PONG, "token": msg["token"]}))
            if op == P.REGISTER_IMAGE:
                images["registered"].append(f"{msg['image_id']}:{IMG.CODECS.get(msg['codec'], msg['codec'])}")
                images["highest"] = max(images["highest"], msg["image_id"])
            if op == P.FREE_IMAGE:
                images["freed"].append(str(msg["image_id"]))
            if op == P.DRAW_IMAGE:
                images["drawn"].append(msg["image_id"])
            if op == P.BEGIN_DOCUMENT:
                regions.clear()
                full.clear()
                images["drawn"] = []     # a document cut before its END leaves none behind
            if op == P.INTERACTIVE_REGION:
                regions.append((msg["bounds"], msg["parent_id"]))
                full.append(msg)
            if op == P.INTERACTION_RESULT:
                print(f"  RESULT {msg['seq']} {P.OUTCOMES.get(msg['outcome'], msg['outcome'])}"
                      f"{' NOT_SUBMITTED' if msg['flags'] & 1 else ''} revision {msg['revision']}")
            if op == P.IMAGE_PLACEHOLDER:
                images["placeholders"].append(P.PLACEHOLDER_REASONS.get(msg["reason"], ("?",))[0])
            if op == P.BEGIN_DOCUMENT:
                if images["registered"] or images["freed"]:
                    print(f"  images: before the document: registered {' '.join(images['registered']) or '-'}; "
                          f"freed {' '.join(images['freed']) or '-'}")
                    images["registered"], images["freed"] = [], []
                revision = msg["revision"]
                revisions.append(revision)
                print(f"  document {revision}: {msg['url'].decode()} {msg['width'] / 64:.0f}x"
                      f"{msg['height'] / 64:.0f} flags {msg['flags']} cost {msg['cost']}")
            if op == P.ERROR:
                print(f"  ERROR {msg['code']}: {msg['message'].decode()}")
            if op == P.SCROLL_TO:
                note = next((n for n in f.notes if n.startswith("scroll:")), "")
                print(f"  SCROLL_TO {P.SCROLL_REASONS.get(msg['reason'], msg['reason'])} revision "
                      f"{msg['revision']} {msg['x'] / 64:g},{msg['y'] / 64:g}"
                      f"{' URL_ONLY' if msg['flags'] & P.SCROLL_URL_ONLY else ''}"
                      f"{' ' + msg['url'].decode('ascii', 'replace') if msg['url'] else ''}: {note[8:]}")
                if msg["reason"] == 1:
                    print(f"  position {dec.checker.position}")
                    if P.SCROLL_TO in stop:
                        return op
            if op == P.END_DOCUMENT:
                ph = {}
                for r in images["placeholders"]:
                    ph[r] = ph.get(r, 0) + 1
                print(f"  images: registered {' '.join(images['registered']) or '-'}; freed "
                      f"{' '.join(images['freed']) or '-'}; placeholders "
                      f"{' '.join(f'{k}x{v}' for k, v in sorted(ph.items())) or '-'}")
                images["registered"], images["freed"], images["placeholders"] = [], [], []
                images["shown"], images["drawn"] = images["drawn"], []
                print(f"  position {dec.checker.position}")
                if a.interaction:
                    seen = set()
                    for r in full:
                        if r["target_node"] in seen:
                            continue
                        seen.add(r["target_node"])
                        k = P.REGION_KINDS.get(r["kind"], r["kind"])
                        fl = P.fmt_bits_all(r["flags"], P.REGION_FLAGS.get(r["kind"], []))
                        t = r["text"]
                        what = (f" value {len(t)} bytes crc {zlib.crc32(t):08x}" if r["kind"] == P.TEXT_INPUT
                                else f" {t.decode('ascii', 'replace')}" if r["kind"] == P.LINK else "")
                        print(f"  region {r['target_node']} {k} {fl}{what}")
            if op in (P.DOWNLOAD_OFFER, P.DOWNLOAD_DATA, P.DOWNLOAD_END):
                on_download(op, msg)
            if op in stop and op != P.SCROLL_TO:   # SCROLL_TO: only a FRAGMENT answers (above)
                return op
            if deadline and time.monotonic() > deadline:
                return None

    try:
        frames_until({P.HELLO_ACK})
        for act in a.actions:
            kind, _, arg = act.partition(":")
            print(act)
            nowait = kind.startswith("_")
            kind = kind.lstrip("_")
            if kind == "go":
                s.sendall(P.encode_frame({"op": P.NAVIGATE, "url": arg.encode("cp1252")}))
            elif kind == "back":
                s.sendall(P.encode_frame({"op": P.BACK}))
            elif kind == "resize":
                w, h = (int(x) for x in arg.split("x"))
                s.sendall(P.encode_frame({"op": P.RESIZE, "width": w, "height": h}))
                # a document laid out for a wider viewport may still come (one in transit, or
                # an interaction's refresh, which the RESIZE waits for): the widest width
                # declared is accepted, as the Win32 client does (D-086)
                sess.viewport = (max(w, sess.viewport[0]), h)
            elif kind == "click":
                v = [float(x) for x in arg.split(",")]
                if len(v) < 3:
                    px_, py_ = int(v[0]), int(v[1])     # the device pixel clicked
                    # region edges rounded to device pixels as libsplitweb does
                    # (sw_rect_device: floor((v + 32) / 64)), half-open
                    hits = [par for (bx, by, bw, bh), par in regions
                            if (bx + 32) >> 6 <= px_ < (bx + bw + 32) >> 6
                            and (by + 32) >> 6 <= py_ < (by + bh + 32) >> 6]
                    if not hits:
                        print("  no link there: not sent")
                        continue
                    v.append(hits[-1])
                s.sendall(P.encode_frame({"op": P.CLICK, "revision": revision,
                                          "layer_id": int(v[2]),
                                          "x": int(v[0] * 64), "y": int(v[1] * 64), "button": 0,
                                          "flags": 0, "seq": 0, "target_node": 0,
                                          "scroll_x": 0, "scroll_y": 0}))
            elif kind in ("iclick", "ckind", "type"):
                if not a.interaction:
                    raise SystemExit(f"{kind} needs --interaction")
                if kind == "type":
                    spec, _, text = arg.partition("=")
                    sub = text.endswith("!")
                    text = text[:-1] if sub else text
                    if text.startswith("x*") and text[2:].isdigit():
                        text = "x" * int(text[2:])
                    data = text.replace("\\n", "\r\n").encode("cp1252")
                    num, _, rv = spec.partition("@")
                    fields = []
                    for r in full:
                        if r["kind"] == P.TEXT_INPUT and r["target_node"] not in fields:
                            fields.append(r["target_node"])
                    if not 1 <= int(num) <= len(fields):
                        print(f"  no text field {num}: not sent")
                        continue
                    rev = revision if not rv else revisions[-2] if rv == "prev" else int(rv)
                    seq[0] += 1
                    s.sendall(P.encode_frame({"op": P.INPUT_TEXT, "revision": rev, "seq": seq[0],
                                              "target_node": fields[int(num) - 1], "flags": 1 if sub else 0,
                                              "reserved": 0, "text": data}))
                else:
                    where, _, sy = arg.partition("@")
                    sy = float(sy or 0)
                    if kind == "ckind":
                        kname, _, nth = where.partition("#")
                        kk = {"link": P.LINK, "button": P.BUTTON, "text": P.TEXT_INPUT, "checkbox": P.CHECKBOX}[kname]
                        cand = [r for r in full if r["kind"] == kk]
                        if not 1 <= int(nth or 1) <= len(cand):
                            print(f"  no {kname} {nth}: not sent")
                            continue
                        r = cand[int(nth or 1) - 1]
                        bx, by, bw, bh = r["bounds"]
                        x, y = bx + bw // 2, by + bh // 2
                    else:
                        px_, py_ = (float(v) for v in where.split(","))
                        x, y = int(px_ * 64), int(py_ * 64)
                        hits = [r for r in full if r["bounds"][0] <= x < r["bounds"][0] + r["bounds"][2]
                                and r["bounds"][1] <= y < r["bounds"][1] + r["bounds"][3]]
                        if not hits:
                            print("  no region there: not sent")
                            continue
                        r = hits[-1]
                    seq[0] += 1
                    s.sendall(P.encode_frame({"op": P.CLICK, "revision": revision, "layer_id": r["parent_id"],
                                              "x": x, "y": y, "button": 0, "flags": 0, "seq": seq[0],
                                              "target_node": r["target_node"], "scroll_x": 0,
                                              "scroll_y": int(sy * 64)}))
                print(f"  sent seq {seq[0]}")
                if not nowait:
                    frames_until({P.INTERACTION_RESULT, P.ERROR})
                continue
            elif kind in ("forward", "reload"):
                s.sendall(P.encode_frame({"op": P.FORWARD if kind == "forward" else P.RELOAD}))
            elif kind == "stop":
                s.sendall(P.encode_frame({"op": P.STOP}))
                continue
            elif kind == "wait":
                deadline = time.monotonic() + float(arg)
                frames_until(set())
                deadline = None
                continue
            elif kind == "dl":
                url, _, how = arg.partition(",")
                m, _, lim = (how or "accept").partition("@")
                mode.update(mode=m, limit=int(lim) if lim else None)
                s.sendall(P.encode_frame({"op": P.NAVIGATE, "url": url.encode("cp1252")}))
                if m == "stall":
                    deadline = time.monotonic() + 3
                    end = frames_until({P.DOWNLOAD_END, P.ERROR})
                    deadline = None
                    if end is not None or not dl:
                        continue
                    print(f"  stalled at {dl['received']} bytes for 3 s; cancelling")
                    s.sendall(P.encode_frame({"op": P.DOWNLOAD_CANCEL, "download_id": dl["id"],
                                              "reason": 2, "reserved": 0}))
                    dl["state"] = "cancelling"
                if not nowait:
                    frames_until({P.DOWNLOAD_END, P.ERROR})
                continue
            elif kind == "dlend":
                if dl:
                    frames_until({P.DOWNLOAD_END, P.ERROR})
                else:
                    print("  no download running")
                continue
            elif kind == "dlcancel":
                if dl.get("state") != "active":
                    print("  no download running: not sent")
                    continue
                print(f"  cancelling download {dl['id']} at {dl['received']} bytes")
                s.sendall(P.encode_frame({"op": P.DOWNLOAD_CANCEL, "download_id": dl["id"],
                                          "reason": 2, "reserved": 0}))
                dl["state"] = "cancelling"
                dl["user_cancel"] = True
                if not nowait:
                    frames_until({P.DOWNLOAD_END, P.ERROR})
                continue
            elif kind == "report":
                code, _, subj = arg.partition(",")
                if subj.startswith("drawn"):
                    if not subj[5:].isdigit():
                        raise SystemExit(f"report subject {subj!r}: drawnN needs N >= 1")
                    k = int(subj[5:])
                    if not 1 <= k <= len(images["shown"]):
                        print(f"  not sent: the last document drew {len(images['shown'])} images")
                        continue
                    subj = images["shown"][k - 1]
                else:
                    subj = images["highest"] if subj == "last" else revision if subj == "rev" else int(subj, 0)
                s.sendall(P.encode_frame({"op": P.CLIENT_ERROR, "code": int(code), "fatal": 0,
                                          "subject": subj, "message": b"scripted report"}))
                continue
            elif kind == "ping":
                s.sendall(P.encode_frame({"op": P.PING, "token": int(arg)}))
                frames_until({P.PONG})
                continue
            else:
                raise SystemExit(f"unknown action {act!r}")
            if not nowait:
                frames_until({P.END_DOCUMENT, P.ERROR, P.SCROLL_TO})
    except Closed as e:
        print(f"  {e}")
    s.close()
    for p in dec.finish():
        problem(p)
    print(f"{count['bytes']} bytes, {count['frames']} frames, {count['problems']} problems")
    for p in shown:
        print("  ", p)
    return 1 if count["problems"] else 0


if __name__ == "__main__":
    sys.exit(main())
