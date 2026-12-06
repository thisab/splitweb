"""Host check of the synthetic server: a scripted client, and the reference checker.

Usage:
  python3 tools/synthetic/check.py [--host 127.0.0.1] [--port 8091] [--format rgb555]
         [--max-message N] [--image-cache N] [--document-budget N] [--viewport WxH]
         [--no-sticky] [--no-stretch] [--faces 1,2,...] ACTION...

Actions: go:URL, back, resize:WxH, click:X,Y[,LAYER] (document coordinates, pixels),
ping:TOKEN. After each action but ping the client waits for END_DOCUMENT or ERROR.

The whole server-to-client stream is then checked by the reference decoder against the
declared capabilities (refclient/splitweb/protocol.py): every problem it finds is
printed, and the exit status is 1 if there is any.
"""
import argparse
import socket
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient"))
from splitweb import protocol as P  # noqa: E402
from splitweb.palette import standin_palette  # noqa: E402

FMT = {"pal8": 1, "rgb555": 2, "rgb565": 3, "rgb888": 4}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8091)
    ap.add_argument("--format", choices=FMT, default="rgb555")
    ap.add_argument("--max-message", type=int, default=65536)
    ap.add_argument("--image-cache", type=int, default=3 << 20)
    ap.add_argument("--document-budget", type=int, default=0)
    ap.add_argument("--viewport", default="640x400")
    ap.add_argument("--no-sticky", action="store_true")
    ap.add_argument("--no-stretch", action="store_true")
    ap.add_argument("--faces", default=",".join(str(i) for i in range(1, 13)))
    ap.add_argument("actions", nargs="+")
    a = ap.parse_args()
    vw, vh = (int(x) for x in a.viewport.split("x"))
    fmt = FMT[a.format]
    faces = [int(x) for x in a.faces.split(",") if x]
    feats = [f for f, off in ((P.F_STICKY, a.no_sticky), (P.F_STRETCH, a.no_stretch)) if not off]
    tl = [P.encode_tlv(P.T_VIEWPORT, {"width": vw, "height": vh}),
          P.encode_tlv(P.T_PIXEL_FORMATS, {"formats": [fmt]}),
          P.encode_tlv(P.T_CHARSETS, {"charsets": [1]}),
          P.encode_tlv(P.T_LIMITS, {"max_message": a.max_message, "image_cache": a.image_cache,
                                    "document_budget": a.document_budget})]
    if fmt == 1:
        tl.append(P.encode_tlv(P.T_PALETTE, {"colors": standin_palette()}))
    for f in faces:
        fam = (b"Arial", b"Times New Roman", b"Courier New")[(f - 1) // 4]
        tl.append(P.encode_tlv(P.T_FONT, {"face_id": f, "style": (f - 1) % 4, "flags": 1, "charset": 1,
                                          "family": fam, "strikes": []}))
    tl.append(P.encode_tlv(P.T_FEATURES, {"features": feats}))

    s = socket.create_connection((a.host, a.port), timeout=30)
    s.sendall(P.client_preamble() + P.encode_frame({"op": P.HELLO, "tlvs": tl}))
    got = bytearray()
    pos = 8
    revision = 0

    def need(n):
        while len(got) < n:
            b = s.recv(65536)
            if not b:
                raise SystemExit("connection closed by the server")
            got.extend(b)

    def frames_until(stop):
        nonlocal pos, revision
        while True:
            need(pos + 6)
            n, op = struct.unpack_from("<IH", got, pos)
            need(pos + 6 + n)
            msg = None
            if op in P.SCHEMAS:
                msg, _ = P.decode_payload(op, bytes(got[pos + 6:pos + 6 + n]))
            pos += 6 + n
            if op == P.PING:
                s.sendall(P.encode_frame({"op": P.PONG, "token": msg["token"]}))
            if op == P.BEGIN_DOCUMENT:
                revision = msg["revision"]
                print(f"  document {revision}: {msg['url'].decode()} {msg['width'] / 64:.0f}x"
                      f"{msg['height'] / 64:.0f} flags {msg['flags']} cost {msg['cost']}")
            if op == P.ERROR:
                print(f"  ERROR {msg['code']}: {msg['message'].decode()}")
            if op in stop:
                return op

    need(8)
    frames_until({P.HELLO_ACK})
    for act in a.actions:
        kind, _, arg = act.partition(":")
        print(act)
        if kind == "go":
            s.sendall(P.encode_frame({"op": P.NAVIGATE, "url": arg.encode("cp1252")}))
        elif kind == "back":
            s.sendall(P.encode_frame({"op": P.BACK}))
        elif kind == "resize":
            w, h = (int(x) for x in arg.split("x"))
            vw = w
            s.sendall(P.encode_frame({"op": P.RESIZE, "width": w, "height": h}))
        elif kind == "click":
            v = [float(x) for x in arg.split(",")]
            s.sendall(P.encode_frame({"op": P.CLICK, "revision": revision, "layer_id": int(v[2]) if len(v) > 2 else 0,
                                      "x": int(v[0] * 64), "y": int(v[1] * 64), "button": 0}))
        elif kind == "ping":
            s.sendall(P.encode_frame({"op": P.PING, "token": int(arg)}))
            frames_until({P.PONG})
            continue
        frames_until({P.END_DOCUMENT, P.ERROR})
    s.close()
    sess = P.Session("s2c", preamble=True, max_message=a.max_message, image_cache=a.image_cache,
                     document_budget=a.document_budget, palette=256,
                     faces={f: (True, {}) for f in faces}, viewport=None)
    _, frames, problems = P.decode_stream(bytes(got), sess)
    problems += [f"frame at {f.offset} ({P.NAMES.get(f.op, hex(f.op))}): {p}" for f in frames for p in f.problems]
    print(f"{len(got)} bytes, {len(frames)} frames, {len(problems)} problems")
    for p in problems[:30]:
        print("  ", p)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
