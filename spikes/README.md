# Milestone 0: extraction spike (throwaway)

Compares three data sources for the display tree: CDP `DOMSnapshot`, CDP `LayerTree`,
and an injected engine-agnostic JS walker. The results and the recommendation are in
`docs/DECISIONS.md` (D-006).

## Run

```sh
python3 -m venv .venv
.venv/bin/pip install playwright pillow numpy
.venv/bin/python -m playwright install chromium   # ~125 MB into ~/.cache/ms-playwright

.venv/bin/python spikes/extract.py            # all sites, or: extract.py hn github
.venv/bin/python spikes/analyze.py            # prints the markdown tables
```

## Files

- `extract.py`: loads each site at 800x600 and writes `out/<site>/`:
  - `domsnapshot.json`, `layertree.json`, `jswalker.json`: raw output of each source.
  - `screenshot_viewport.png`, `screenshot_full.png`: reference screenshots.
  - `meta.json`: timings, byte sizes, counts.
- `jswalker.js`: the injected walker. Uses only standard APIs, including per-character
  `Range.getClientRects()`.
- `analyze.py`: rebuilds each page from each source and diffs the result against the
  screenshot. Writes:
  - `out/<site>/recon_*.png`: full reconstructions.
  - `out/<site>/compare_viewport.png`: side-by-side view.
  - `out/report.json` and `out/report.md`.
- `out/extract_log.jsonl`: one summary line per site from the last run.

`out/` is not committed. A summary (scores and side-by-side images) is in `docs/m0/`.

The sites change daily, so a rerun will not reproduce these numbers exactly.

# Milestone 2: text positioning accuracy and headless fingerprint

Results and method: `docs/m2/README.md` (D-046 to D-049). Same virtualenv; no extra
packages (the TrueType parser in `textval_analyze.py` uses the standard library only).

```sh
.venv/bin/python spikes/m2/textval_capture.py     # all sites, or: textval_capture.py hn g1
.venv/bin/python spikes/m2/textval_analyze.py     # prints tables, writes out/m2/report.json
.venv/bin/python spikes/m2/fingerprint.py         # headless only; writes out/m2/fingerprint.json
xvfb-run -a .venv/bin/python spikes/m2/fingerprint.py --headed   # also headed Chromium
```

- `m2/textval_capture.py`: maps fonts to Liberation with kerning and ligatures off, then
  records per-character positions (walker), the platform fonts per element
  (`CSS.getPlatformFontsForNode`) and DOMSnapshot text boxes. Writes `out/m2/<site>.json`.
- `m2/textval_analyze.py`: derives positions from the Liberation `hmtx` tables under each
  font size model and position model, classifies runs by error source, and reports drift
  per line and the DOMSnapshot-only pipeline.
- `m2/fingerprint.py`: the UA and client-hint headers sent with the navigation, and
  `navigator.userAgent`, `userAgentData` and `webdriver`, with and without the configured
  User-Agent, for the headless shell and (with `--headed`, under Xvfb) headed Chromium.

The scripts are kept as a regression check: the font size model is empirical and must be
re-validated against each new Chromium version (D-046).
