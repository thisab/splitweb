"""Images on the wire (C2g g3): the shared session core, its encoder (imgenc) and planner (imgplan)
behind the synthetic server, and a subset with the browsing server. Every stream is checked
twice, independently of the server's own code:
- by the protocol 0.4 reference decoder (refclient/splitweb, StreamDecoder) with the session
  parameters the client declared: every rule of PROTOCOL.md 9.4, 9.10 and 10.5, U <= A - max(R, D)
  evaluated at each END_DOCUMENT;
- by the model below, written from PROTOCOL.md 10.5 and the C2g plan 3.2-3.4 alone: ids, the
  per-image limits, U and D at every frame, the release rules (never a free of an image the
  document being sent refers to; outside a document, never one the last document refers to),
  no message for a gone id, and the frame order of plan 3.3.
Covered: document transitions, reuse, memory pressure, placeholders of every reason, client
reports (scripted refusals, OUT_OF_MEMORY on an image and on a revision, DECODE_FAILED,
DECODE_NO_MEMORY, hostile subjects), id exhaustion, zero budget, R = A, RAW-only and the other
codec sets, --no-jpeg, the pixel formats, masks. JPEG fidelity is not judged here (a sanity
bound only: the thresholds are the subject of the C2g g6 study). The browsing test needs the
Chromium sandbox (no ulimit -v). Run from server/."""
import importlib.util
import io
import os
import socket
import subprocess
import sys
import threading
import time
import unittest
import zlib

from tests import BROWSER_ARGS

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, "refclient"))
sys.path.insert(0, os.path.join(ROOT, "server"))
sys.path.insert(0, HERE)

from splitweb import images as IMG  # noqa: E402
from splitweb import protocol as P  # noqa: E402
from splitweb.palette import standin_palette  # noqa: E402

SERVER = os.path.join(ROOT, "tools", "synthetic", "server.py")
CHECK = os.path.join(ROOT, "tools", "synthetic", "check.py")
ALL = [2, 3, 7, 8, 9, 10, 11, 12]
KIB = 1024
PH = {v[0]: k for k, v in P.PLACEHOLDER_REASONS.items()}      # "TOO_LARGE" -> 1


def synthetic_module():
    """tools/synthetic/server.py, for its test-page sources (not started)."""
    spec = importlib.util.spec_from_file_location("synthetic_server", SERVER)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class Server:
    def __init__(self, *extra, script=SERVER):
        self.port = free_port()
        self.p = subprocess.Popen([sys.executable, script, "--plaintext", "--port", str(self.port)]
                                  + list(extra), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                  text=True)
        out = ""
        while "listening" not in out:
            line = self.p.stdout.readline()
            if not line and self.p.poll() is not None:
                raise RuntimeError("the server exited before listening:\n" + out)
            out += line
        self.lines = [out]
        # the log is read all along: a full pipe would block the server's writes
        self.reader = threading.Thread(target=lambda: self.lines.extend(self.p.stdout), daemon=True)
        self.reader.start()

    def stop(self):
        self.p.terminate()
        self.p.wait(60)
        self.reader.join(30)
        self.p.stdout.close()
        return "".join(self.lines)


class Model:
    """PROTOCOL.md 10.5 and the C2g plan 3.2-3.4, from the stream alone."""

    def __init__(self, lim):
        self.lim = lim
        self.held = {}              # id -> (encoded_cost, decoded_cost or 0 for RAW)
        self.highest = 0
        self.last_refs = set()
        self.doc = None             # {"refs", "freed", "points"} while a document is open
        self.errors = []

    def err(self, text):
        if len(self.errors) < 50:
            self.errors.append(text)

    def u(self):
        return sum(e for e, _ in self.held.values())

    def point(self):
        """U and the ids held after a frame, for the check at END_DOCUMENT."""
        if self.doc is not None:
            self.doc["points"].append((self.u(), dict(self.held)))
        else:
            d = max((self.held[i][1] for i in self.last_refs if i in self.held), default=0)
            self.limit_check(self.u(), d, "outside a document")

    def limit_check(self, u, d, where):
        lim = self.lim
        if u > lim["image_budget"] - max(lim["decode_reserve"], d):
            self.err(f"{where}: U {u} > A - max(R, D {d})")
        if len(self.held) > lim["max_images"]:
            self.err(f"{where}: {len(self.held)} images > max_images")

    def register(self, m):
        i, codec, d, e = m["image_id"], m["codec"], m["decoded_size"], m["encoded_size"]
        if i <= self.highest:
            self.err(f"id {i} not above {self.highest} (B10)")
        self.highest = max(self.highest, i)
        if self.doc is None:
            self.err(f"REGISTER_IMAGE {i} outside a document (plan 3.2 rule 5)")
        if e > self.lim["max_encoded"]:
            self.err(f"image {i}: encoded_size {e} > max_encoded (B3)")
        if codec != IMG.RAW and 64 + d > self.lim["max_decoded"]:
            self.err(f"image {i}: decoded_cost {64 + d} > max_decoded (B3)")
        if codec == IMG.JPEG and m["width"] > IMG.JPEG_MAX_WIDTH:
            self.err(f"image {i}: JPEG width {m['width']} (B3)")
        self.held[i] = (64 + e, 64 + d if codec != IMG.RAW else 0)
        self.point()

    def free(self, i):
        if i not in self.held:
            self.err(f"FREE_IMAGE {i}: not held (B5)")
            return
        if self.doc is None and i in self.last_refs:
            self.err(f"FREE_IMAGE {i} outside a document: the last document refers to it")
        if self.doc is not None:
            self.doc["freed"].add(i)
        del self.held[i]
        self.point()

    def data(self, i):
        if i not in self.held:
            self.err(f"IMAGE_DATA for {i}, which is not held (plan 3.2 rule 4)")

    def refer(self, i):
        if self.doc is not None:
            self.doc["refs"].add(i)

    def begin(self):
        self.doc = {"refs": set(), "freed": set(), "points": []}
        self.doc["points"].append((self.u(), dict(self.held)))

    def end(self):
        d = self.doc
        for i in d["freed"] & d["refs"]:
            self.err(f"image {i} freed inside the document that refers to it")
        for u, held in d["points"]:
            refs = (self.last_refs | d["refs"]) & set(held)
            dd = max((held[i][1] for i in refs), default=0)
            self.limit_check(u, dd, "inside a document")
        self.last_refs = d["refs"] & set(self.held)
        self.doc = None

    def refused(self, i):
        self.held.pop(i, None)


class Client:
    """A scripted protocol 0.4 client: the reference decoder sees every byte."""

    def __init__(self, port, fmt=P.RGB555, A=4 * 1024 * KIB, R=1024 * KIB, max_encoded=None,
                 max_decoded=None, max_images=1024, features=ALL, budget=0, viewport=(640, 400)):
        me = A - R if max_encoded is None else max_encoded
        md = A if max_decoded is None else max_decoded
        self.lim = {"max_message": 65536, "document_budget": budget, "max_images": max_images,
                    "image_budget": A, "decode_reserve": R, "max_encoded": me, "max_decoded": md}
        self.fmt = fmt
        tl = [P.encode_tlv(P.T_VIEWPORT, {"width": viewport[0], "height": viewport[1]}),
              P.encode_tlv(P.T_PIXEL_FORMATS, {"formats": [fmt]}),
              P.encode_tlv(P.T_CHARSETS, {"charsets": [1]}),
              P.encode_tlv(P.T_LIMITS, self.lim),
              P.encode_tlv(P.T_FEATURES, {"features": list(features)})]
        if fmt == P.PAL8:
            tl.append(P.encode_tlv(P.T_PALETTE, {"colors": standin_palette()}))
        for f in range(1, 13):
            fam = (b"Arial", b"Times New Roman", b"Courier New")[(f - 1) // 4]
            tl.append(P.encode_tlv(P.T_FONT, {"face_id": f, "style": (f - 1) % 4, "flags": 1,
                                              "charset": 1, "family": fam, "strikes": []}))
        self.sess = P.Session("s2c", preamble=True, max_message=65536, image_budget=A, decode_reserve=R,
                              max_encoded=me, max_decoded=md, max_images=max_images,
                              document_budget=budget, palette=256,
                              faces={f: (True, {}) for f in range(1, 13)}, viewport=viewport,
                              offered=list(features))
        self.dec = P.StreamDecoder(self.sess)
        self.model = Model(self.lim)
        self.problems, self.docs, self.token = [], [], 0
        self.outside = {"freed": []}        # frees since the last END_DOCUMENT
        self.cur = None
        self.images = {}                    # id -> (width, height, format, codec, bytes)
        self.s = socket.create_connection(("127.0.0.1", port), timeout=60)
        self.s.sendall(P.client_preamble() + P.encode_frame({"op": P.HELLO, "tlvs": tl}))
        self.pending = []
        self.first = self.until({P.HELLO_ACK, P.ERROR})
        self.features = []
        if self.first.op == P.HELLO_ACK:
            for e in self.first.msg["tlvs"]:
                if e["type"] == P.T_FEATURES:
                    self.features = P.parse_tlv(P.T_FEATURES, e["raw"])[0]["features"]

    def handle(self, f):
        self.problems += [f"{P.NAMES.get(f.op, hex(f.op))} at {f.offset}: {p}" for p in f.problems]
        op, m, md = f.op, f.msg, self.model
        if m is None:
            return
        if op == P.BEGIN_DOCUMENT:
            self.cur = {"rev": m["revision"], "url": m["url"].decode(), "cost": m["cost"],
                        "flags": m["flags"], "before": self.outside["freed"], "registered": [],
                        "freed": [], "draws": [], "masks": [], "placeholders": [], "order": ["BEGIN"],
                        "geometry": []}
            self.outside = {"freed": []}
            md.begin()
        elif op == P.REGISTER_IMAGE:
            md.register(m)
            self.images[m["image_id"]] = [m["width"], m["height"], m["format"], m["codec"], bytearray()]
            if self.cur is not None:
                self.cur["registered"].append((m["image_id"], m["codec"], m["width"], m["height"]))
                self.cur["order"].append("REGISTER")
        elif op == P.IMAGE_DATA:
            md.data(m["image_id"])
            if m["image_id"] in self.images:
                self.images[m["image_id"]][4] += m["data"]
        elif op == P.FREE_IMAGE:
            md.free(m["image_id"])
            (self.cur["freed"] if self.cur is not None else self.outside["freed"]).append(m["image_id"])
            if self.cur is not None:
                self.cur["order"].append("FREE")
        elif op in (P.DRAW_IMAGE, P.DRAW_MASK):
            md.refer(m["image_id"])
            self.cur["draws" if op == P.DRAW_IMAGE else "masks"].append(m["image_id"])
            self.cur["order"].append("RECORD")
            if op == P.DRAW_IMAGE:
                self.cur["geometry"].append(self.geometry(m))
        elif op == P.IMAGE_PLACEHOLDER:
            self.cur["placeholders"].append(P.PLACEHOLDER_REASONS[m["reason"]][0])
            self.cur["order"].append("RECORD")
            self.cur["geometry"].append(self.geometry(m))
        elif op in P.OBJECT_OPS and self.cur is not None:
            self.cur["order"].append("RECORD")
        elif op == P.DEFINE_FONT and self.cur is not None:
            self.cur["order"].append("FONT")
        elif op == P.END_DOCUMENT:
            md.end()
            self.cur["order"].append("END")
            self.docs.append(self.cur)
            self.cur = None
        elif op == P.PING:
            self.s.sendall(P.encode_frame({"op": P.PONG, "token": m["token"]}))

    @staticmethod
    def geometry(m):
        return tuple(m[k] for k in ("object_id", "parent_id", "paint_order", "header_flags", "clip", "dest"))

    def until(self, ops, token=None, timeout=60):
        t0 = time.monotonic()
        while True:
            while self.pending:
                f = self.pending.pop(0)
                self.handle(f)
                if f.op in ops and (token is None or (f.msg and f.msg.get("token") == token)):
                    return f
            if time.monotonic() - t0 > timeout:
                raise AssertionError(f"nothing of {ops} within {timeout} s")
            b = self.s.recv(65536)
            if not b:
                raise ConnectionError("closed by the server")
            self.pending += self.dec.feed(b)

    def sync(self):
        """Everything the server sent before answering this PING has been handled."""
        self.token += 1
        self.s.sendall(P.encode_frame({"op": P.PING, "token": self.token}))
        self.until({P.PONG}, token=self.token)

    def go(self, url):
        n = len(self.docs)
        self.s.sendall(P.encode_frame({"op": P.NAVIGATE, "url": url.encode("cp1252")}))
        f = self.until({P.END_DOCUMENT, P.ERROR})
        self.sync()
        return self.docs[n] if f.op == P.END_DOCUMENT else None

    def back(self):
        n = len(self.docs)
        self.s.sendall(P.encode_frame({"op": P.BACK}))
        self.until({P.END_DOCUMENT, P.ERROR})
        self.sync()
        return self.docs[n]

    def reload(self):
        """RELOAD: the entry shown, as a new document (a NAVIGATE to the URL shown is answered
        with a SCROLL_TO, PROTOCOL.md 10.9)."""
        n = len(self.docs)
        self.s.sendall(P.encode_frame({"op": P.RELOAD}))
        self.until({P.END_DOCUMENT, P.ERROR})
        self.sync()
        return self.docs[n]

    def report(self, code, subject):
        """A non-fatal CLIENT_ERROR; returns the frees the server answered with."""
        n = len(self.outside["freed"])
        self.s.sendall(P.encode_frame({"op": P.CLIENT_ERROR, "code": code, "fatal": 0,
                                       "subject": subject, "message": b"scripted"}))
        self.sync()
        return self.outside["freed"][n:]

    def refuse(self, i):
        """The client refused registration i (as when it could not allocate it): the decoder
        and the model forget it, as a real client keeps nothing of a refused image."""
        self.dec.checker.images.pop(i, None)
        self.dec.checker.refused.add(i)
        self.model.refused(i)

    def decoded(self, i):
        """The decoded session-format bytes of image i (RAW, DEFLATE), or the RGB Pillow image
        of a JPEG."""
        w, h, fmt, codec, data = self.images[i]
        if codec == IMG.RAW:
            return bytes(data)
        if codec == IMG.DEFLATE:
            return zlib.decompress(bytes(data))
        from PIL import Image
        return Image.open(io.BytesIO(bytes(data))).convert("RGB")

    def close(self):
        self.s.close()
        self.problems += self.dec.finish()
        return self.problems + self.model.errors

    def check(self, test):
        problems = self.close()
        test.assertEqual(problems, [])


def ok(test, client):
    test.assertEqual(client.problems + client.model.errors, [])


class SyntheticImages(unittest.TestCase):
    maxDiff = None

    @classmethod
    def setUpClass(cls):
        cls.srv = Server()
        cls.syn = synthetic_module()

    @classmethod
    def tearDownClass(cls):
        log = cls.srv.stop()
        assert "internal error" not in log, log[-3000:]

    def client(self, **kw):
        return Client(self.srv.port, **kw)

    def test_frame_order(self):
        """Plan 3.3: frees and registrations, then fonts, then records, inside the document."""
        c = self.client()
        for url in ("http://scene.invalid/page", "http://test.invalid/photos", "http://scene.invalid/masks"):
            d = c.go(url)
            order = [x for i, x in enumerate(d["order"]) if i == 0 or x != d["order"][i - 1]]
            seen = [x for x in order if x in ("REGISTER", "FREE", "FONT", "RECORD")]
            first_font = seen.index("FONT") if "FONT" in seen else len(seen)
            first_record = seen.index("RECORD")
            self.assertTrue(all(x in ("REGISTER", "FREE") for x in seen[:min(first_font, first_record)]), order)
            self.assertNotIn("REGISTER", seen[first_record:])
            self.assertNotIn("FREE", seen[first_record:])
        c.check(self)

    def test_transitions_reuse_and_release(self):
        """Two image-heavy documents that share one image, in a budget that holds about one of
        them: the shared image is reused under its id, room comes from frees the release rules
        allow, and nothing is freed that a paintable document needs."""
        # RAW only: D = 0, so U alone limits (752 000 + 668 000 bytes of pixels, room 896 KiB)
        c = self.client(A=1024 * KIB, R=128 * KIB, features=[2, 3])
        d1 = c.go("http://test.invalid/photos")
        d2 = c.go("http://test.invalid/photos2")
        d3 = c.back()
        d4 = c.go("http://test.invalid/photos2")
        ok(self, c)
        ids1 = set(d1["draws"])
        self.assertTrue(set(d2["draws"]) & ids1, "the shared image is drawn under the same id")
        self.assertTrue(d2["freed"] or d2["before"], "room came from frees")
        reg = [r[0] for d in (d1, d2, d3, d4) for r in d["registered"]]
        self.assertEqual(reg, sorted(reg))
        self.assertEqual(len(reg), len(set(reg)))
        # a reused image is never registered again while held
        for d in (d2, d3, d4):
            self.assertFalse({r[0] for r in d["registered"]} & set(d["draws"]) - {r[0] for r in d["registered"]})
        self.assertEqual(d2["before"], [])                 # nothing was needed before BEGIN
        self.assertTrue(set(d2["freed"]) <= ids1 - set(d2["draws"]))   # only previous-document images
        self.assertEqual(d2["placeholders"], [])
        c.check(self)
        # with JPEG, D (the largest decoded cost referred to) limits the room: same checks
        c = self.client(A=600 * KIB, R=64 * KIB)
        for d in (c.go("http://test.invalid/photos"), c.go("http://test.invalid/photos2"), c.back(),
                  c.go("http://test.invalid/photos2"), c.go("http://scene.invalid/masks"), c.back()):
            self.assertLessEqual(set(d["placeholders"]), {"CACHE_FULL", "TOO_LARGE"})
        self.assertIn(IMG.JPEG, {r[1] for d in c.docs for r in d["registered"]})
        c.check(self)

    def test_frees_before_begin_for_a_reuse(self):
        """Plan 3.3: a reused image counts in D from BEGIN_DOCUMENT; when it raises D, the room
        comes from images no paintable document needs, freed BEFORE BEGIN_DOCUMENT (the budget
        is chosen so that this happens with the encoder's current output; the checks hold for
        any budget)."""
        c = self.client(A=290 * KIB, R=16 * KIB)
        seq = ("http://test.invalid/photos2", "http://test.invalid/photos", "http://test.invalid/many",
               "http://test.invalid/photos2")
        ds = [c.go(u) for u in seq]
        ok(self, c)
        last = ds[-1]
        self.assertTrue(last["before"], [d["before"] for d in ds])
        reused = set(last["draws"]) - {r[0] for r in last["registered"]}
        self.assertTrue(reused)
        self.assertFalse(set(last["before"]) & (set(ds[-2]["draws"]) | set(last["draws"])))
        c.check(self)

    def test_pressure_and_cache_full(self):
        """A budget below one document's images: the pressure rule, then CACHE_FULL placeholders
        for what does not fit; max_images 2; every pixel image drawn or replaced (9.10.1)."""
        for kw in ({"A": 64 * KIB, "R": 16 * KIB}, {"A": 600 * KIB, "R": 64 * KIB, "max_images": 2}):
            c = self.client(**kw)
            for url in ("http://test.invalid/photos", "http://test.invalid/photos2", "http://test.invalid/photos"):
                d = c.go(url)
                n = len(self.syn.TEST_PAGES[url])
                self.assertEqual(len(d["draws"]) + len(d["placeholders"]), n)
                self.assertIn("CACHE_FULL", d["placeholders"])
                self.assertLessEqual(set(d["placeholders"]), {"CACHE_FULL", "TOO_LARGE"})
            c.check(self)

    def test_zero_budget_and_reserve_only(self):
        """B7, B8: no REGISTER_IMAGE at all, every pixel image TOO_LARGE, masks not drawn, and
        nothing encoded (the session's store log)."""
        for A, R in ((0, 0), (300 * KIB, 300 * KIB)):
            c = self.client(A=A, R=R)
            for url in ("http://test.invalid/photos", "http://scene.invalid/masks", "http://scene.invalid/page"):
                d = c.go(url)
                self.assertEqual(d["registered"], [])
                self.assertEqual(d["masks"], [])
                self.assertEqual(d["draws"], [])
                self.assertEqual(set(d["placeholders"]), {"TOO_LARGE"})
            c.check(self)
        # nothing encoded: ServerOptions.test_zero_budget_encodes_nothing (the store's log)

    def test_pal8_smoke_codecs(self):
        """The physical smoke script NQ8 (docs/d/D-PLANNING-NOTES.md §2) relies on the unchanged
        policy giving both codecs in PAL8: with the limits the Pentium 233 declared (C2g plan
        §16) and the stand-in palette, the photographs of test.invalid/photos are DEFLATE
        (L <= 4 J) and the 560 x 480 photograph of test.invalid/photo-large is JPEG (q 50)."""
        c = self.client(fmt=P.PAL8, A=15186176, R=2531029, max_encoded=12655147, max_decoded=14237040)
        d = c.go("http://test.invalid/photos")
        self.assertEqual({r[1] for r in d["registered"]}, {IMG.DEFLATE})
        d = c.go("http://test.invalid/photo-large")
        self.assertEqual([r[1] for r in d["registered"]], [IMG.JPEG])
        self.assertEqual(d["placeholders"], [])
        c.check(self)

    def test_codec_sets_and_formats(self):
        """RAW-only, DEFLATE-only, JPEG-only and all codecs, in each pixel format: only the
        enabled codecs; RAW and DEFLATE images decode to exactly the server's packing of the
        source (the session format); JPEG decodes to the right size (fidelity: C2g g6)."""
        from swcore import imgenc as E
        sources = {}
        for url, items in self.syn.TEST_PAGES.items():
            if url.endswith("photos"):
                for seed, w, h, _, _ in items:
                    sources[(w, h)] = self.syn.photo(w, h, seed)
        for fmt in (P.RGB555, P.PAL8, P.RGB565, P.RGB888):
            for feats, allowed in (([2, 3], {IMG.RAW}), ([2, 3, 11], {IMG.RAW, IMG.DEFLATE}),
                                   ([2, 3, 12], {IMG.RAW, IMG.JPEG}), (ALL, {IMG.RAW, IMG.DEFLATE, IMG.JPEG})):
                with self.subTest(fmt=fmt, features=feats):
                    c = self.client(fmt=fmt, features=feats, A=8 * 1024 * KIB, R=1024 * KIB)
                    d = c.go("http://test.invalid/photos")
                    self.assertEqual(d["placeholders"], [])
                    codecs = {r[1] for r in d["registered"]}
                    self.assertLessEqual(codecs, allowed)
                    pal = tuple(standin_palette()) if fmt == P.PAL8 else ()
                    for i, codec, w, h in d["registered"]:
                        got = c.decoded(i)
                        if codec == IMG.JPEG:
                            self.assertEqual(got.size, (w, h))
                            import numpy as np
                            err = np.abs(np.asarray(got, dtype=np.int32)
                                         - np.asarray(sources[(w, h)], dtype=np.int32)).mean()
                            self.assertLess(err, 40, "sanity only, not a fidelity threshold")
                        else:
                            self.assertEqual(got, E.pack(sources[(w, h)], fmt, pal), (i, codec))
                    c.check(self)

    def test_too_large_reasons(self):
        """TOO_LARGE: max_encoded below every form; the JPEG width limit (no J above 4096 px)
        when RAW does not fit; max_decoded below the decoded cost leaves RAW eligible (D-137 U2)."""
        c = self.client(features=[2, 3, 12], A=300 * KIB, R=100 * KIB, max_encoded=100 * KIB)
        d = c.go("http://test.invalid/wide")         # 4200 x 24: S 201 600 > max_encoded, no J
        self.assertEqual(d["placeholders"], ["TOO_LARGE"])
        self.assertEqual(len(d["registered"]), 1)
        c.check(self)
        c = self.client(features=ALL, A=300 * KIB, R=100 * KIB, max_encoded=4 * KIB)
        d = c.go("http://test.invalid/photos")
        self.assertEqual(set(d["placeholders"]), {"TOO_LARGE"})
        c.check(self)
        # max_decoded below every image's decoded cost: codecs are not eligible, RAW is
        c = self.client(features=ALL, A=900 * KIB, R=100 * KIB, max_decoded=1024)
        d = c.go("http://test.invalid/photos")
        self.assertEqual({r[1] for r in d["registered"]}, {IMG.RAW})
        c.check(self)

    def test_reports_refusal_and_out_of_memory(self):
        """CACHE_OVERFLOW (a scripted refusal) and OUT_OF_MEMORY on an image id: the content is
        registered again under a new id by the next document; no IMAGE_DATA or FREE_IMAGE for
        the refused id afterwards; the image named by OUT_OF_MEMORY stays counted until freed
        and is never referred to again (D-137 U3)."""
        c = self.client()
        d1 = c.go("http://test.invalid/photos")
        victim = d1["registered"][-1][0]
        c.refuse(victim)
        self.assertEqual(c.report(8, victim), [])
        d2 = c.reload()
        self.assertNotIn(victim, d2["draws"])
        self.assertEqual(len(d2["registered"]), 1)
        again = d2["registered"][0][0]
        self.assertGreater(again, victim)
        self.assertNotIn(victim, d2["freed"] + d2["before"])
        # OUT_OF_MEMORY naming an image the last document refers to: freed after the next
        # BEGIN_DOCUMENT, never referred to again, its content registered under a new id
        target = d2["draws"][0]
        self.assertEqual(c.report(11, target), [])          # the last document refers to it
        d3 = c.reload()
        self.assertIn(target, d3["freed"])
        self.assertNotIn(target, d3["draws"])
        self.assertTrue(all(r[0] > again for r in d3["registered"]))
        # OUT_OF_MEMORY naming an image no document refers to: freed at once
        d4 = c.go("http://test.invalid/photos2")
        gone = [i for i in d3["draws"] if i not in d4["draws"] and i in c.model.held]
        self.assertTrue(gone)
        self.assertEqual(c.report(11, gone[0]), [gone[0]])
        ok(self, c)
        c.check(self)

    def test_out_of_memory_revision_halves_the_document_budget(self):
        c = self.client(budget=20000)
        d1 = c.go("http://scene.invalid/page")
        self.assertTrue(d1["flags"] & 2)                    # truncated to 20000
        self.assertLessEqual(d1["cost"], 20000)
        c.report(11, d1["rev"])
        d2 = c.reload()
        self.assertLessEqual(d2["cost"], 10000)
        c.check(self)

    def test_placeholder_geometry(self):
        """9.10.1: an IMAGE_PLACEHOLDER has the header and destination of the DRAW_IMAGE it
        replaces: the same page with no budget and with room for everything."""
        for url in ("http://test.invalid/photos", "http://scene.invalid/page", "http://workload.invalid/hn"):
            full, none = self.client(), self.client(A=0, R=0)
            a, b = full.go(url), none.go(url)
            self.assertEqual(a["placeholders"], [])
            self.assertEqual(len(b["placeholders"]), len(a["geometry"]))
            self.assertEqual(a["geometry"], b["geometry"])
            self.assertEqual(a["cost"], b["cost"])
            full.check(self)
            none.check(self)

    def test_without_stretch(self):
        """A DRAW_IMAGE whose destination differs from the image's size, for a client without
        STRETCHED_IMAGES: IMAGE_PLACEHOLDER UNAVAILABLE in its place, never left out."""
        c = self.client(features=[2, 7, 8, 11, 12])
        d = c.go("http://scene.invalid/images-rgb555")
        self.assertEqual(d["placeholders"], ["UNAVAILABLE", "UNAVAILABLE"])     # 2x and 1/2
        self.assertEqual(len(d["draws"]), 5)
        c.check(self)

    def test_out_of_memory_subject_both_image_and_revision(self):
        """D-137 U3: subject 1 names revision 1 and image 1: both rules apply. The image stays
        counted until freed after the next BEGIN_DOCUMENT and is never referred to again; the
        document budget is halved."""
        c = self.client(budget=20000)
        d1 = c.go("http://scene.invalid/page")
        self.assertEqual((d1["rev"], d1["registered"][0][0]), (1, 1))
        self.assertIn(1, d1["draws"])
        self.assertEqual(c.report(11, 1), [])
        d2 = c.reload()
        self.assertIn(1, d2["freed"])
        self.assertNotIn(1, d2["draws"])
        self.assertLessEqual(d2["cost"], 10000)
        c.check(self)

    def test_decode_failed_and_no_memory(self):
        """DECODE_FAILED: the id is freed when allowed and the content is drawn with
        DECODING_FAILED from then on, never sent again (U15). DECODE_NO_MEMORY changes nothing."""
        c = self.client()
        d1 = c.go("http://test.invalid/photos")
        bad, keep = d1["draws"][0], d1["draws"][1]
        self.assertEqual(c.report(12, bad), [])             # the last document refers to it
        self.assertEqual(c.report(13, keep), [])
        d2 = c.reload()
        self.assertEqual(d2["placeholders"], ["DECODING_FAILED"])
        self.assertIn(bad, d2["freed"])
        self.assertEqual(d2["registered"], [])
        self.assertIn(keep, d2["draws"])
        d3 = c.reload()
        self.assertEqual(d3["placeholders"], ["DECODING_FAILED"])
        self.assertEqual(d3["registered"], [])
        c.check(self)

    def test_corrupt_test_image(self):
        """The synthetic test page of the network scripts (NI, C2g g4): its first image is sent
        DEFLATE-only and does not decode (the reference decoder says so; a client answers
        DECODE_FAILED), its neighbour normally; after the report the content is
        DECODING_FAILED. Without DEFLATE the image has no eligible form (TOO_LARGE)."""
        c = self.client()
        d1 = c.go("http://test.invalid/corrupt")
        bad = d1["draws"][0]
        self.assertEqual([r[1] for r in d1["registered"] if r[0] == bad], [IMG.DEFLATE])
        self.assertTrue(any("DEFLATE decoding fails" in p for p in c.problems), c.problems)
        c.problems = [p for p in c.problems if "DEFLATE decoding fails" not in p]
        self.assertEqual(c.report(12, bad), [])
        d2 = c.reload()
        self.assertEqual(d2["placeholders"], ["DECODING_FAILED"])
        self.assertIn(bad, d2["freed"])
        self.assertEqual(len(d2["draws"]), 1)
        c.check(self)
        c = self.client(features=[2, 3, 7, 8, 9, 10])
        d = c.go("http://test.invalid/corrupt")
        self.assertEqual(d["placeholders"], ["TOO_LARGE"])
        self.assertEqual([r[1] for r in d["registered"]], [IMG.RAW])
        c.check(self)

    def test_hostile_reports(self):
        """Subjects never sent, 0, far above the highest id, repeated: no frames, no change in
        the next document."""
        c = self.client()
        d1 = c.go("http://test.invalid/photos")
        for code in (8, 11, 12, 13):
            for subj in (0, 999999, 0xFFFFFFFF, 0xFFFFFFFF, 999999):
                self.assertEqual(c.report(code, subj), [])
        for k in range(300):
            c.report(13, 5000 + k)
        d2 = c.reload()
        self.assertEqual((d2["registered"], d2["freed"], d2["before"], d2["placeholders"]), ([], [], [], []))
        self.assertEqual(sorted(d2["draws"]), sorted(d1["draws"]))
        c.check(self)

    def test_masks(self):
        """Masks (9.9): registered in their coverage format, lossless, with features 9 and 10;
        without them, no DRAW_MASK and no mask registration."""
        c = self.client()
        d = c.go("http://scene.invalid/masks")
        fmts = {c.images[i][2] for i in d["masks"]}
        self.assertEqual(fmts, {P.MASK1, P.MASK2})
        self.assertTrue(all(c.images[i][3] != IMG.JPEG for i in d["masks"]))
        c.check(self)
        c = self.client(features=[2, 3, 11, 12])
        d = c.go("http://scene.invalid/masks")
        self.assertEqual(d["masks"], [])
        self.assertTrue(all(c.images[r[0]][2] not in (P.MASK1, P.MASK2) for r in d["registered"]))
        c.check(self)

    def test_codecs_scene_placeholders(self):
        """S11: its own placeholders pass through; the DRAW_IMAGE of an image never registered
        becomes UNAVAILABLE; its JPEG is decoded and encoded again by the policy (U16)."""
        c = self.client()
        d = c.go("http://scene.invalid/codecs")
        self.assertEqual(sorted(d["placeholders"]),
                         sorted(["TOO_LARGE", "CACHE_FULL", "UNAVAILABLE", "DECODING_FAILED", "UNAVAILABLE",
                                 "CACHE_FULL", "UNAVAILABLE"]))
        c.check(self)

    def test_workload_transitions_win32_profile(self):
        """The 2.5b workloads in a Win32-sized budget (profile 4: A 3 MiB), in sequence and back."""
        c = self.client(A=3 * 1024 * KIB, R=1024 * KIB, max_images=512, budget=838860)
        for url in ("http://workload.invalid/wikipedia", "http://workload.invalid/github",
                    "http://workload.invalid/hn", "http://workload.invalid/g1", "http://workload.invalid/discourse"):
            c.go(url)
        c.back()
        c.back()
        c.check(self)


class ServerOptions(unittest.TestCase):
    def test_no_jpeg(self):
        srv = Server("--no-jpeg")
        try:
            c = Client(srv.port)
            self.assertNotIn(P.F_JPEG, c.features)
            self.assertIn(P.F_DEFLATE, c.features)
            d = c.go("http://test.invalid/photos")
            self.assertNotIn(IMG.JPEG, {r[1] for r in d["registered"]})
            self.assertEqual(d["placeholders"], [])
            c.check(self)
        finally:
            log = srv.stop()
        self.assertNotIn("internal error", log)

    def test_id_exhaustion(self):
        """D-137 U14: with ids starting 16 below the end, 16 images are registered and every other
        new image is UNAVAILABLE; ids never wrap; reuse goes on."""
        srv = Server("--first-image-id", str(0xFFFFFFF0))
        try:
            c = Client(srv.port)
            d1 = c.go("http://test.invalid/many")
            self.assertEqual([r[0] for r in d1["registered"]], list(range(0xFFFFFFF0, 0x100000000)))
            self.assertEqual(d1["placeholders"], ["UNAVAILABLE"] * 24)
            d2 = c.reload()
            self.assertEqual(d2["registered"], [])
            self.assertEqual(sorted(d2["draws"]), sorted(d1["draws"]))
            d3 = c.go("http://test.invalid/photos")
            self.assertEqual(set(d3["placeholders"]), {"UNAVAILABLE"})
            c.check(self)
        finally:
            log = srv.stop()
        self.assertNotIn("internal error", log)

    def test_report_logging_is_bounded(self):
        srv = Server()
        try:
            c = Client(srv.port)
            c.go("http://test.invalid/photos")
            for k in range(400):
                c.report(13, 7000 + k)
            for k in range(50):
                c.report(13, 7000)
            c.check(self)
        finally:
            log = srv.stop()
        n = sum(1 for line in log.splitlines() if "CLIENT_ERROR 13" in line)
        self.assertEqual(n, 256)

    def test_zero_budget_encodes_nothing(self):
        srv = Server()
        try:
            c = Client(srv.port, A=0, R=0)
            c.go("http://test.invalid/photos")
            c.go("http://scene.invalid/masks")
            c.check(self)
            time.sleep(0.3)
        finally:
            log = srv.stop()
        self.assertIn("candidate store: 0 images encoded", log)


class BrowseImages(unittest.TestCase):
    """The browsing server (Chromium, sandbox on) on local test pages, through the synthetic
    checker (tools/synthetic/check.py: the reference decoder on every byte), for several image
    profiles."""

    def test_image_at_fold(self):
        """A 600x450 image at y=360 exceeds half of a 640x810 document at a
        640x400 viewport. Keep its destination on the wire even when capture is refused."""
        import pagesrv
        web = pagesrv.start()
        self.addCleanup(web.server_close)
        self.addCleanup(web.shutdown)
        origin = f"127.0.0.1:{web.server_address[1]}"
        srv = Server("--allow-test-origin", origin, *BROWSER_ARGS, script=os.path.join(ROOT, "server", "browse.py"))
        self.addCleanup(srv.stop)
        dest = (0, 360 * 64, 600 * 64, 450 * 64)

        for height, reasons, limits in ((400, ["UNAVAILABLE"], {}),
                                        (900, [], {}),
                                        (400, ["TOO_LARGE"], {"A": 0, "R": 0})):
            with self.subTest(height=height, reasons=reasons):
                c = Client(srv.port, viewport=(640, height), **limits)
                self.addCleanup(c.s.close)
                doc = c.go(f"http://{origin}/image-at-fold.html")
                c.check(self)
                self.assertEqual(doc["placeholders"], reasons)
                self.assertEqual([geo[-1] for geo in doc["geometry"]], [dest])
                if reasons:
                    self.assertEqual((doc["registered"], doc["draws"]), ([], []))
                else:
                    [(image_id, _, w, h)] = doc["registered"]
                    self.assertEqual((w, h), (600, 450))
                    self.assertEqual(doc["draws"], [image_id])

    def test_profiles(self):
        import pagesrv
        web = pagesrv.start()
        H = f"127.0.0.1:{web.server_address[1]}"
        srv = Server("--allow-test-origin", H, *BROWSER_ARGS, script=os.path.join(ROOT, "server", "browse.py"))
        runs = {}
        try:
            for name, opts in (("default", []), ("zero", ["--image-budget", "0", "--decode-reserve", "0"]),
                               ("raw", ["--no-deflate", "--no-jpeg"]),
                               ("tight", ["--image-budget", "40000", "--decode-reserve", "10000",
                                          "--max-images", "3"])):
                r = subprocess.run([sys.executable, CHECK, "--port", str(srv.port)] + opts
                                   + [f"go:http://{H}/fidelity.html", f"go:http://{H}/boxes.html", "back",
                                      "resize:800x500"], capture_output=True, text=True, timeout=300)
                runs[name] = r.stdout + r.stderr
        finally:
            log = srv.stop()
            web.shutdown()
            web.server_close()
        self.assertNotIn("internal error", log)
        for name, out in runs.items():
            with self.subTest(profile=name):
                self.assertIn(" 0 problems", out, out[-3000:])
                lines = [x.strip() for x in out.splitlines() if x.strip().startswith("images: registered")]
                self.assertEqual(len(lines), 4, out[-3000:])
        zero = [x for x in runs["zero"].splitlines() if "images: registered" in x]
        self.assertTrue(all("registered -;" in x and "TOO_LARGEx" in x for x in zero), zero)
        self.assertTrue(all("CACHE_FULL" not in x and "UNAVAILABLE" not in x for x in zero), zero)
        raw = [x for x in runs["raw"].splitlines() if "images: registered" in x]
        self.assertTrue(all("DEFLATE" not in x and "JPEG" not in x for x in raw), raw)
        self.assertIn(":RAW", " ".join(raw))
        default = " ".join(x for x in runs["default"].splitlines() if "images: registered" in x)
        self.assertNotIn("placeholders TOO_LARGE", default)
        tight = " ".join(x for x in runs["tight"].splitlines() if "images: registered" in x)
        self.assertIn("CACHE_FULL", tight)


if __name__ == "__main__":
    unittest.main()
