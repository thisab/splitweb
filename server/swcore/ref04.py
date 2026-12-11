"""The protocol 0.4 Python reference (`refclient/splitweb`), the codec of the server core.

Since C2g g3 the server speaks protocol 0.4 and imports the reference under its own name,
`splitweb`; the frozen 0.3 copy (`refclient/v03`) must not be loaded in the same process.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT / "refclient") not in sys.path:
    sys.path.insert(0, str(ROOT / "refclient"))

from splitweb import images as IMG  # noqa: E402
from splitweb import protocol as P  # noqa: E402

# the 0.4 codec (its image limits), not the frozen 0.3 copy; P.VERSION itself may be changed by
# tools/synthetic/other_version.py, which emulates a server of another version
assert "image_budget" in getattr(P, "LIMITS_FIELDS", ()), "the 0.4 reference is required"
