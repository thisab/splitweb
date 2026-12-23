# server/

The Splitweb servers' code. Installation, configuration, startup and troubleshooting are
in [`docs/RUNNING.md`](../docs/RUNNING.md), section 5.

| Path | What |
|---|---|
| `browse.py` | the browsing server (milestone 2 phases 1 and 2): real websites through Chromium, links, history and, with INTERACTION, clicks and text entry |
| `swcore/` | protocol session, document building and image cache, shared with the synthetic server (`tools/synthetic/server.py`, which needs nothing from here but `swcore/`) |
| `browsing/worker.py` | the session's Chromium thread: loads, captures and converts pages; Stop and stale results (D-094) |
| `browsing/chromium.py` | one sandboxed Chromium per session, its process and memory accounting, the startup check |
| `browsing/sysbrowser.py`, `browsing/browserconf.py`, `browsing/updates.py`, `browsing/profiles/` | the operating system's own Chromium: configuration, ownership and version checks, outstanding updates (D-235, `docs/d/SYSTEM-BROWSER.md`) |
| `browsing/qualify.py`, `check_browser.py` | the checks a system browser must pass before it serves anyone, and the same checks from the command line |
| `browsing/netguard.py` | the filtering proxy every Chromium request goes through (D-092) |
| `browsing/convert.py`, `browsing/fonts.py` | DOMSnapshot to protocol objects; Liberation font metrics (D-093) |
| `browsing/interact.py`, `browsing/world.py` | clicks and entered text replayed in the page, settling and refreshes (protocol 0.5, PROTOCOL.md 10.12, D-195); the isolated world the capture and interaction scripts run in (D-192) |
| `check_sandbox.py` | reports whether Chromium's sandbox works on this host |
| `requirements.txt` | pinned Python packages (licenses in `THIRD_PARTY.md`) |
| `tests/` | tests (local HTML pages, no internet): `cd server && ../.venv/bin/python -m unittest discover -s tests -t .`. `SPLITWEB_TEST_BROWSER=headed` runs them on the other backend, `SPLITWEB_TEST_SOURCE=system` with `SPLITWEB_TEST_BROWSER_CONFIG=<file>` on the installed browser (D-238; `tests/__init__.py`) |

Navigation and limits: `docs/RUNNING.md` 5.6 and 5.7, D-093 and D-094.
