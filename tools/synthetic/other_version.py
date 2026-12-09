"""The synthetic server answering as a server of another 0.x protocol version, for tests of
the refusal (PROTOCOL.md 6.2, 6.3; D-114). It refuses every client of the current version
with VERSION_UNSUPPORTED and its reason, through the same code as the real server.

Usage: python3 tools/synthetic/other_version.py MAJOR.MINOR [server.py options]
       e.g. python3 tools/synthetic/other_version.py 0.4 --plaintext --port 8095
"""
import runpy
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "refclient" / "v03"))
from splitweb import protocol as P  # noqa: E402

if len(sys.argv) < 2 or sys.argv[1].count(".") != 1:
    raise SystemExit(__doc__)
major, minor = (int(x) for x in sys.argv[1].split("."))
if (major, minor) == P.VERSION:
    raise SystemExit(f"{sys.argv[1]} is the current version")
P.VERSION = (major, minor)
sys.argv = [str(ROOT / "tools" / "synthetic" / "server.py")] + sys.argv[2:]
runpy.run_path(sys.argv[0], run_name="__main__")
