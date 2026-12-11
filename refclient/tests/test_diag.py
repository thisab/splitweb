"""Placeholder diagnostics (decode.py --diag, splitweb/diag.py; C2h h3).

Run from the repo root: python3 -m unittest discover -s refclient/tests -v
Snapshots are regenerated only by refclient/tests/gen_diag.py --write.
"""
import json
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import gen_diag  # noqa: E402
from splitweb import diag  # noqa: E402
from splitweb import protocol as P  # noqa: E402

DECODE = ROOT / "refclient" / "decode.py"


def placeholder(oid, reason, w=640, h=640):
    return {"op": P.IMAGE_PLACEHOLDER, "object_id": oid, "parent_id": 0, "paint_order": oid,
            "header_flags": 0, "clip": None, "dest": (0, 0, w, h), "reason": reason}


def document(*objs, revision=7):
    msgs = [{"op": P.BEGIN_DOCUMENT, "revision": revision, "width": 800 * 64,
             "height": 600 * 64, "background": (255, 255, 255), "flags": 0,
             "cost": 32 * len(objs), "url": b"", "title": b""}]
    msgs += list(objs)
    msgs.append({"op": P.END_DOCUMENT, "revision": revision, "object_count": len(objs),
                 "build_ms": 0})
    return b"".join(P.encode_frame(m) for m in msgs)


def events_of(data):
    return diag.diagnose(data, P.Session("s2c"))


def kinds(events, kind):
    return [e for e in events if e["event"] == kind]


class SnapshotTests(unittest.TestCase):
    def test_snapshots(self):
        for name in gen_diag.INPUTS:
            with self.subTest(name):
                want = (gen_diag.DIR / f"{name}.jsonl").read_text(encoding="ascii")
                self.assertEqual(gen_diag.produce(name), want)

    def test_snapshot_checker_passes(self):
        self.assertEqual(gen_diag.main([]), 0)


class FormatTests(unittest.TestCase):
    def test_deterministic_sorted_and_environment_free(self):
        for name in gen_diag.INPUTS:
            a, b = gen_diag.produce(name), gen_diag.produce(name)
            self.assertEqual(a, b)
            self.assertNotIn(str(ROOT), a)
            lines = a.splitlines()
            for ln in lines:
                obj = json.loads(ln)
                self.assertEqual(list(obj), sorted(obj))
            self.assertEqual(json.loads(lines[0])["event"], "stream")
            self.assertEqual(json.loads(lines[0])["schema"], diag.SCHEMA)
            self.assertEqual(json.loads(lines[-1])["event"], "summary")

    def test_events_in_frame_order(self):
        ev = events_of(document(placeholder(1, 2), placeholder(2, 0), placeholder(3, 4)))
        frames = [e["frame"] for e in ev if e["event"] in ("placeholder", "problem")]
        self.assertEqual(frames, sorted(frames))


class ValidityTests(unittest.TestCase):
    def test_defined_reasons_are_valid(self):
        ev = events_of(document(*(placeholder(i, i) for i in (1, 2, 3, 4))))
        ph = kinds(ev, "placeholder")
        self.assertEqual([e["reason_name"] for e in ph],
                         ["TOO_LARGE", "CACHE_FULL", "UNAVAILABLE", "DECODING_FAILED"])
        self.assertTrue(all(e["valid"] for e in ph))
        self.assertTrue(all(e["revision"] == 7 for e in ph))
        self.assertEqual(kinds(ev, "problem"), [])
        s = ev[-1]
        self.assertEqual(s["placeholders"], {"TOO_LARGE": 1, "CACHE_FULL": 1, "UNAVAILABLE": 1,
                                             "DECODING_FAILED": 1})
        self.assertEqual((s["invalid_placeholders"], s["problems"]), (0, 0))

    def test_undefined_reasons_are_violations(self):
        for reason in (0, 5, 255):
            with self.subTest(reason=reason):
                ev = events_of(document(placeholder(1, reason)))
                ph, = kinds(ev, "placeholder")
                self.assertFalse(ph["valid"])
                self.assertIsNone(ph["reason_name"])
                self.assertIsNone(ph["text"])
                self.assertEqual(ph["reason"], reason)
                pr, = kinds(ev, "problem")
                self.assertEqual(pr["text"], f"placeholder reason {reason} is not defined")
                self.assertEqual(pr["frame"], ph["frame"])
                s = ev[-1]
                self.assertEqual(sum(s["placeholders"].values()), 0)   # never counted as a reason
                self.assertEqual((s["invalid_placeholders"], s["problems"]), (1, 1))

    def test_empty_destination_is_a_violation(self):
        for w, h in ((0, 640), (640, 0), (0, 0), (-64, 640)):
            with self.subTest(w=w, h=h):
                ev = events_of(document(placeholder(1, 1, w, h)))
                ph, = kinds(ev, "placeholder")
                self.assertFalse(ph["valid"])
                self.assertEqual(ph["reason_name"], "TOO_LARGE")
                self.assertIn("placeholder dest is empty", [p["text"] for p in kinds(ev, "problem")])
                self.assertEqual(ev[-1]["placeholders"]["TOO_LARGE"], 0)

    def test_stream_problem_has_no_frame(self):
        data = document(placeholder(1, 1))
        ev = events_of(data[:-3])                       # END_DOCUMENT cut short
        stream_level = [e for e in kinds(ev, "problem") if e["frame"] is None]
        self.assertTrue(stream_level)
        self.assertTrue(all(e["offset"] is None and e["op"] is None for e in stream_level))
        self.assertEqual(ev[-1]["problems"], len(kinds(ev, "problem")))


class CommandLineTests(unittest.TestCase):
    def cli(self, *args):
        return subprocess.run([sys.executable, str(DECODE), *args], capture_output=True,
                              text=True, cwd=str(ROOT))

    def test_default_output_unchanged(self):
        vec = ROOT / "protocol" / "vectors" / "80_placeholder.vec"
        r = self.cli(str(vec))
        self.assertEqual(r.stdout, vec.with_suffix(".txt").read_text(encoding="ascii"))
        self.assertEqual(r.returncode, 1)

    def test_diag_output_and_status(self):
        vec = ROOT / "protocol" / "vectors" / "80_placeholder.vec"
        r = self.cli(str(vec), "--diag")
        self.assertEqual(r.stdout, (gen_diag.DIR / "80_placeholder.jsonl").read_text(encoding="ascii"))
        self.assertEqual(r.returncode, 1)
        r = self.cli(str(gen_diag.S11_BIN), "--diag", "--direction", "s2c", "--preamble",
                     "--max-message", "65536", "--pixel-format", "2", "--features", "2,3,9,10,11,12")
        self.assertEqual(r.stdout, (gen_diag.DIR / "S11_codecs.jsonl").read_text(encoding="ascii"))
        self.assertEqual(r.returncode, 1)                # S11 draws an unregistered image on purpose


if __name__ == "__main__":
    unittest.main()
