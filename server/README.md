# server/

The Splitweb servers' code. Installation, configuration, startup and troubleshooting are
in [`docs/RUNNING.md`](../docs/RUNNING.md), section 5.

| Path | What |
|---|---|
| `browse.py` | the browsing server (milestone 2 phase 1): real websites through Chromium |
| `swcore/` | protocol session, document building and image cache, shared with the synthetic server (`tools/synthetic/server.py`, which needs nothing from here but `swcore/`) |
| `browsing/chromium.py` | one sandboxed Chromium per session, its process and memory accounting, the startup check |
| `browsing/netguard.py` | the filtering proxy every Chromium request goes through (D-092) |
| `browsing/convert.py`, `browsing/fonts.py` | DOMSnapshot to protocol objects; Liberation font metrics (D-093) |
| `check_sandbox.py` | reports whether Chromium's sandbox works on this host |
| `requirements.txt` | pinned Python packages (licenses in `THIRD_PARTY.md`) |
| `tests/` | tests (local HTML pages, no internet): `cd server && ../.venv/bin/python -m unittest discover -s tests -t .` |

Limits of phase 1: `docs/RUNNING.md` 5.6 and D-093.
