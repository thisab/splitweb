"""The browsing server with test-only observation (D8.5): server/browse.py unchanged, plus
log lines that the concurrency harness (tests/d85run.py) reads. Nothing here changes what
the server decides or sends: each hook calls the original first and only logs afterwards;
a failure of the observation itself is logged and never reaches the session.

Added log lines, after each document's per-image records (the server's --log-images):
  d85 strategy {...}   the session's resizing statistics (imgresize.Strategy.stats), cumulative
  d85 records [...]    the document's per-image records (imgenc.record), with the resize result
and once per session, after Chromium has started:
  d85 chromium {...}   the pids of the session's Chromium processes (browser first)

Usage: as server/browse.py (same options), e.g.
  .venv/bin/python server/tests/obs_browse.py --plaintext --port 8094 --log-images ...
"""
import json
import sys
from pathlib import Path

SERVER = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SERVER))

import browse  # noqa: E402
from swcore import session as S  # noqa: E402

FIELDS = ("image_id", "kind", "w", "h", "fmt", "s", "l", "j", "q", "sampling", "preferred", "why",
          "chosen", "reason", "placeholder", "glyph", "decoded_cost", "resized", "encode_ms")


def _jsonable(v):
    if isinstance(v, (bytes, bytearray)):
        return v.hex()
    if isinstance(v, (tuple, list)):
        return [_jsonable(x) for x in v]
    if isinstance(v, dict):
        return {str(k): _jsonable(x) for k, x in v.items()}
    if isinstance(v, (str, int, float, bool)) or v is None:
        return v
    return repr(v)


_log_images = S.Session.log_images


def log_images(self, plan):
    _log_images(self, plan)
    try:
        st = getattr(self, "strategy", None)
        if st is not None:
            S.log(self.sid, "d85 strategy " + json.dumps(_jsonable(st.stats), sort_keys=True))
        recs = [{f: _jsonable(r.get(f)) for f in FIELDS} | {"key": _jsonable(r.get("key"))} for r in plan.records]
        S.log(self.sid, "d85 records " + json.dumps(recs, sort_keys=True))
    except Exception as e:      # observation only
        S.log(self.sid, f"d85 observation failed: {e!r}")


_after_hello = browse.BrowseSession.after_hello


def after_hello(self):
    _after_hello(self)
    try:
        procs = self.worker.browser.processes()
        S.log(self.sid, "d85 chromium " + json.dumps({"browser": self.worker.browser_pid, "procs": procs}))
    except Exception as e:
        S.log(self.sid, f"d85 observation failed: {e!r}")


S.Session.log_images = log_images
browse.BrowseSession.after_hello = after_hello

if __name__ == "__main__":
    browse.main()
