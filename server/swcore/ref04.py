"""The protocol 0.4 Python reference (`refclient/splitweb`), loaded as the package `splitweb04`.

Until the server moves to protocol 0.4 (C2g checkpoint g3), `swcore.session` imports the frozen
0.3 reference under the name `splitweb`. The 0.4 encoder and planner (`imgenc`, `imgplan`) and
their tests use the 0.4 reference through this module, so both can live in one process without
a name clash. After g3 this module can become a plain import.
"""
import importlib
import importlib.util
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NAME = "splitweb04"


def _load():
    if NAME not in sys.modules:
        pkg = ROOT / "refclient" / "splitweb"
        spec = importlib.util.spec_from_file_location(NAME, pkg / "__init__.py",
                                                      submodule_search_locations=[str(pkg)])
        mod = importlib.util.module_from_spec(spec)
        sys.modules[NAME] = mod
        spec.loader.exec_module(mod)
    return sys.modules[NAME]


_load()
IMG = importlib.import_module(NAME + ".images")
P = importlib.import_module(NAME + ".protocol")
assert P.VERSION == (0, 4), P.VERSION
