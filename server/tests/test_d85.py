"""D8.5 test infrastructure, host only (no Chromium): the generated gallery is reproducible
and covers the intended kinds, the page server serves it, and the concurrency harness's
comparison detects every kind of divergence it claims to compare (negative controls) while
leaving durations and memory figures out of the equivalence. Run from server/ as the
other tests."""
import copy
from pathlib import Path
import shutil
import subprocess
import time
import hashlib
import os
import sys
import unittest
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import containment as C  # noqa: E402
import d85run as H  # noqa: E402
import gallery as G  # noqa: E402


class GalleryTest(unittest.TestCase):
    def test_reproducible(self):
        for it in (("photo", 800, 600, 11), ("texture", 64, 64, 36), ("edges", 200, 150, 18)):
            self.assertEqual(G.image_png(*it), G.image_png(*it))
        # pinned: integer-only generation gives these bytes on any host
        self.assertEqual(hashlib.sha256(G.image_png("photo", 800, 600, 11)).hexdigest()[:16], "cbee935c7ad1177d")
        self.assertNotEqual(G.image_png("photo", 64, 64, 1), G.image_png("photo", 64, 64, 2))

    def test_sets_distinct_and_kinds(self):
        a, b = set(G.SETS[1]), set(G.SETS[2])
        self.assertFalse(a & b)
        self.assertEqual({k for k, *_ in G.SETS[1]} | {k for k, *_ in G.SETS[2]}, set(G.KINDS))
        with self.assertRaises(ValueError):
            G.image("nosuch", 8, 8, 1)

    def test_policy_coverage(self):
        """Set 1 has photographs that pass the 0.80 floor, photographs that fail it at every
        factor (rejected candidates) and protected images (D6.2 functions, unchanged)."""
        m = G.manifest(1)
        passing = [it for it, _, c, ss in m if c.photo and ss and ss.get(2.0, 0) >= 0.80]
        failing = [it for it, _, c, ss in m if c.photo and ss and all(v < 0.80 for v in ss.values())]
        protected = [it for it, _, c, _ in m if not c.photo]
        self.assertTrue(passing and failing and protected, (passing, failing, protected))
        self.assertIn(("photo", 48, 48, 20), protected)          # below the 64 px minimum side

    def test_page_server(self):
        import pagesrv
        srv = pagesrv.start()
        try:
            port = srv.server_address[1]
            with urllib.request.urlopen(f"http://127.0.0.1:{port}/gallery?set=2") as r:
                html = r.read().decode()
            self.assertEqual(html.count("<img "), len(G.SETS[2]))
            self.assertIn("not photographs", html)
            with urllib.request.urlopen(f"http://127.0.0.1:{port}{G.src('photo', 800, 600, 11)}") as r:
                data = r.read()
            self.assertEqual(data, G.image_png("photo", 800, 600, 11))
            for bad in ("/gimg?kind=nosuch&w=8&h=8&seed=1", "/gallery?set=9"):
                with self.assertRaises(urllib.error.HTTPError) as e:
                    urllib.request.urlopen(f"http://127.0.0.1:{port}{bad}")
                e.exception.close()
                self.assertEqual(e.exception.code, 404)
        finally:
            srv.shutdown()
            srv.server_close()


    def test_gallery_files(self):
        """`gallery.py --write` files serve the same bytes; a changed file is refused; nothing outside
        the files is generated while they are in use."""
        import json
        import tempfile
        import pagesrv
        with tempfile.TemporaryDirectory() as d:
            subprocess.run([sys.executable, "-I", str(Path(__file__).with_name("gallery.py")), "--write", d],
                           check=True, stdout=subprocess.DEVNULL)
            idx = pagesrv.use_gallery_files(d)
            try:
                self.assertEqual(len(idx), sum(len(v) for v in G.SETS.values()))
                self.assertEqual(idx["photo-800x600-11.png"][:16], "cbee935c7ad1177d")
                srv = pagesrv.start()
                try:
                    port = srv.server_address[1]
                    with urllib.request.urlopen(f"http://127.0.0.1:{port}{G.src('dots', 640, 480, 13)}") as r:
                        self.assertEqual(r.read(), G.image_png("dots", 640, 480, 13))
                    with self.assertRaises(urllib.error.HTTPError) as e:     # valid kind, not in the files
                        urllib.request.urlopen(f"http://127.0.0.1:{port}{G.src('photo', 33, 33, 1)}")
                    e.exception.close()
                    self.assertEqual(e.exception.code, 404)
                finally:
                    srv.shutdown()
                    srv.server_close()
            finally:
                pagesrv.GALLERY_FILES = None
            f = Path(d) / "edges-640x480-15.png"
            f.write_bytes(f.read_bytes()[:-1] + b"\0")
            with self.assertRaises(ValueError):
                pagesrv.use_gallery_files(d)
            pagesrv.GALLERY_FILES = None
            self.assertEqual(json.loads((Path(d) / "index.json").read_text())["edges-640x480-15.png"],
                             idx["edges-640x480-15.png"])


CLIENT = """# --format rgb565 ...
protocol 0.4
go:http://127.0.0.1:8097/gallery?set=1
  document 1: http://127.0.0.1:8097/gallery?set=1 760x4200 flags 0 cost 9000
  images: registered 1:JPEG 2:DEFLATE; freed -; placeholders TOO_LARGEx1
  position 0,0
back
  images: before the document: registered -; freed 2
  document 2: http://127.0.0.1:8097/text.html 760x900 flags 0 cost 300
  images: registered -; freed 1; placeholders -
  position 0,0
reload
  document 3: http://127.0.0.1:8097/text.html 760x900 flags 0 cost 300
  images: registered -; freed -; placeholders -
  position 0,0
1234 bytes, 50 frames, 0 problems"""

SERVER = [
    "12:00:00 [1] connection from 127.0.0.1",
    "12:00:00 [1] protocol 0.4; HELLO from ? (?): viewport 760x498, format rgb565, max_message 65536, image_budget 8000000",
    "12:00:01 [1] Chromium started in 900 ms (viewport 760x498, 300 MB resident)",
    '12:00:01 [1] d85 chromium {"browser": 4242, "procs": [["browser", 4242]]}',
    "12:00:03 [1] http://127.0.0.1:8097/gallery?set=1: loaded, capture 431 ms {'reveal_ms': 11, 'fonts_ready': 'ready', "
    "'fonts_ms': 173}, convert 1743 ms; 0 content-visibility:auto revealed; 30 objects; page 760x4200 px; "
    "Chromium 310 MB, server 120 MB resident",
    "12:00:03 [1] http://127.0.0.1:8097/gallery?set=1: outcome: ok",
    '12:00:04 [1] d85 strategy {"classified": 9, "class_hits": 0, "photos": 7, "ssim_runs": 10, "ssim_hits": 0, '
    '"reduced": 3, "protected": {"compression": 2}, "classify_ms": 50.5, "ssim_ms": 400.2, "reduce_ms": 5.0}',
    '12:00:04 [1] d85 records [{"image_id": 1, "kind": "pixel", "w": 400, "h": 300, "chosen": "JPEG", '
    '"resized": [2.0, "fidelity"], "encode_ms": 30.1, "key": "ab"}]',
    "12:00:04 [1] document 1 http://127.0.0.1:8097/gallery?set=1: 30 objects, 9000 bytes, {'registered': 2, "
    "'reused': 0, 'freed': 0, 'placeholders': {'TOO_LARGE': 1}, 'encoded': {'JPEG': 5000}, 'masks_dropped': 0, "
    "'dropped': 0, 'truncated': False, 'U': '5000/6666667'}, 4098 ms",
    "12:00:09 [1] closed: connection closed by the client",
    "12:00:09 [1] Chromium closed",
]


def summary():
    lines = [(float(i), l) for i, l in enumerate(CLIENT.splitlines())]
    c = H.parse_client(lines)
    c["exit"] = 0
    s = H.parse_server([(float(i), l) for i, l in enumerate(SERVER)])[1]
    s["sid"] = 1
    return {"clients": {"A": c}, "server": {"A": s}, "per_session": {"A": {"peak_rss_kib": 1}}}


class HarnessTest(unittest.TestCase):
    def test_parse(self):
        s = summary()
        docs = s["clients"]["A"]["docs"]
        self.assertEqual([d["action"] for d in docs], ["go:http://127.0.0.1:8097/gallery?set=1", "back", "reload"])
        self.assertEqual(docs[0]["registered"], ["1:JPEG", "2:DEFLATE"])
        self.assertEqual(docs[1]["freed"], ["1"])
        self.assertEqual(s["clients"]["A"]["problems"], 0)
        sv = s["server"]["A"]
        self.assertEqual(sv["viewport"], "760x498")
        self.assertEqual(sv["docs"][0]["st"]["U"], "5000/6666667")
        self.assertEqual(sv["chromium"]["browser"], 4242)
        self.assertEqual(len(sv["pages"]), 2)
        self.assertIn("'fonts_ready': 'ready'", sv["pages"][0]["semantic"])     # kept: not a duration
        self.assertNotIn("1743", sv["pages"][0]["semantic"])

    def test_identical_and_timing_only(self):
        a = summary()
        b = copy.deepcopy(a)
        d, n = H.diff(a, b, "A")
        self.assertEqual(d, [])
        self.assertGreater(n, 40)
        # durations and memory figures differ: not a divergence, reported by timing()
        b["server"]["A"]["docs"][0]["ms"] = 99999
        b["server"]["A"]["records"][0][0]["encode_ms"] = 999.0
        b["server"]["A"]["strategy"][0]["ssim_ms"] = 9999.0
        b["server"]["A"]["pages"][0]["semantic"] = H.TIMING.sub("#", SERVER[4].split("] ", 1)[1].replace("431", "9").replace("310 MB", "900 MB"))
        self.assertEqual(H.diff(a, b, "A")[0], [])
        self.assertNotEqual(H.timing(a, "A"), H.timing(b, "A"))

    def test_negative_controls(self):
        """Every compared kind of field: one change, and the comparison names it."""
        def mut(path, value):
            b = copy.deepcopy(summary())
            o = b
            for k in path[:-1]:
                o = o[k]
            o[path[-1]] = value
            return b
        cases = [
            (("clients", "A", "docs", 0, "registered"), ["1:JPEG", "3:DEFLATE"], "client doc 0 registered"),
            (("clients", "A", "docs", 1, "freed"), [], "client doc 1 freed"),
            (("clients", "A", "docs", 0, "placeholders"), "", "client doc 0 placeholders"),
            (("clients", "A", "docs", 2, "cost"), 301, "client doc 2 cost"),
            (("clients", "A", "problems"), 1, "client problems"),
            (("server", "A", "docs", 0, "st", "U"), "5001/6666667", "server doc 0 st.U"),
            (("server", "A", "docs", 0, "st", "encoded"), {"JPEG": 5001}, "server doc 0 st.encoded"),
            (("server", "A", "records", 0, 0, "chosen"), "DEFLATE", "records doc 0 image 0 chosen"),
            (("server", "A", "records", 0, 0, "resized"), None, "records doc 0 image 0 resized"),
            (("server", "A", "records", 0, 0, "image_id"), 2, "records doc 0 image 0 image_id"),
            (("server", "A", "strategy", 0, "ssim_runs"), 11, "strategy doc 0 ssim_runs"),
            (("server", "A", "strategy", 0, "protected"), {"compression": 3}, "strategy doc 0 protected"),
            (("server", "A", "hello"), SERVER[1].split("] ", 1)[1].replace("8000000", "8000001"), "hello"),
            (("server", "A", "pages", 1, "semantic"), "x: outcome: failed", "page 1"),
        ]
        a = summary()
        for path, value, field in cases:
            d, _ = H.diff(a, mut(path, value), "A")
            self.assertEqual([k for k, _, _ in d], [field], path)
        # a missing document is a divergence too
        b = copy.deepcopy(a)
        b["clients"]["A"]["docs"].pop()
        self.assertTrue(any(v == "<missing>" for _, _, v in H.diff(a, b, "A")[0]))


class FakeProc:
    """A /proc stand-in: {pid: [ppid, start, comm, cgroup]}."""

    def __init__(self, procs):
        self.p = procs
        self.killed = []

    def snapshot(self):
        return {pid: (v[0], v[1], v[2]) for pid, v in self.p.items()}

    def stat(self, pid):
        v = self.p.get(pid)
        return (v[0], v[1], v[2]) if v else None

    def cgroup(self, pid):
        v = self.p.get(pid)
        return v[3] if v else None

    def kill(self, pid, sig):
        self.killed.append((pid, sig.name))
        self.p.pop(pid, None)


class ContainmentTest(unittest.TestCase):
    """The containment check (tests/containment.py): ownership by identity, detection of a
    process outside the scope, and cleanup limited to owned processes."""

    def test_detects_outside_and_follows_identity(self):
        S = "/u/app.slice/run-x.scope"
        f = FakeProc({1: [0, 10, "harness", S], 2: [1, 11, "server", S], 3: [2, 12, "chrome", S],
                      50: [0, 5, "unrelated chrome", "/u/app.slice/app-org.chromium.Chromium-50.scope"]})
        c = C.Checker(1, S, f)
        self.assertEqual(c.scan(0.0), [])
        self.assertEqual(len(c.owned), 3)   # 50 is not ours
        f.p[3][3] = "/u/app.slice/app-org.chromium.Chromium-3.scope"       # migrates
        f.p[4] = [3, 13, "renderer", f.p[3][3]]                            # born outside
        f.p[5] = [2, 14, "sub", S + "/child"]                              # a sub-cgroup is inside
        v = c.scan(0.1)
        self.assertEqual(sorted(x["pid"] for x in v), [3, 4])
        self.assertEqual(c.summary()["first_observed_outside"], 1)        # 4 was outside when first seen
        f.p[3][0] = 999                                                    # reparented: still tracked
        f.p[2][0] = 1
        self.assertEqual(c.scan(0.2), [])
        self.assertEqual(len(c.violations), 2)
        # pid reuse: 2 ends, an unrelated process takes pid 2 later; it is not owned
        del f.p[2]
        c.scan(0.3)
        f.p[2] = [7, 40, "someone else", "/elsewhere"]
        self.assertEqual(c.scan(0.4), [])
        self.assertNotIn((2, 40), c.owned)
        # cleanup: owned escaped processes only, never pid 50 or the new pid 2, never the root
        res = c.terminate([i for i in c.alive() if i != c.root] + [(50, 5), (2, 40)])
        self.assertEqual(sorted(res), [3, 4, 5])
        self.assertEqual(sorted(p for p, _ in f.killed), [3, 4, 5])
        self.assertIn(50, f.p)
        self.assertIn(2, f.p)

    def test_pid_reused_before_signal_is_spared(self):
        S = "/s"
        f = FakeProc({1: [0, 1, "harness", S], 2: [1, 2, "chrome", "/out"]})
        c = C.Checker(1, S, f)
        c.scan(0.0)
        f.p[2] = [1, 99, "new", S]          # same pid, other process, between scan and cleanup
        self.assertEqual(c.terminate([(2, 2)]), {})
        self.assertEqual(f.killed, [])

    @unittest.skipUnless(shutil.which("systemd-run") and os.environ.get("XDG_RUNTIME_DIR"),
                         "needs a systemd user session")
    def test_negative_control_real_process(self):
        """A real child that moves itself into another transient user scope is detected and
        ended by identity; a plain child is not flagged."""
        c = C.Checker(os.getpid(), C.own_cgroup())
        plain = subprocess.Popen(["sleep", "30"])
        moved = subprocess.Popen(["systemd-run", "--user", "--scope", "-q", "--collect", "sleep", "30"])
        try:
            found, t = [], 0.0
            end = time.monotonic() + 10
            while time.monotonic() < end and not any(v["pid"] == moved.pid for v in found):
                found += c.scan(t)
                t += 0.1
                time.sleep(0.1)
            self.assertIn(moved.pid, [v["pid"] for v in found])
            self.assertNotIn(plain.pid, [v["pid"] for v in found])
            res = c.terminate([i for i in c.alive() if i[0] in (moved.pid, plain.pid)])
            self.assertEqual(sorted(res), sorted([moved.pid, plain.pid]))
            moved.wait(5)
            plain.wait(5)
        finally:
            for q in (plain, moved):
                if q.poll() is None:
                    q.kill()
                    q.wait(5)


if __name__ == "__main__":
    unittest.main()
