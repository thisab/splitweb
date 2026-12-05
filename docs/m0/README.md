# Milestone 0 summary: scores

Scores from the extraction spike, run on 2026-12-05 with Chromium 159. The analysis is in
`docs/DECISIONS.md` (D-006).

Screenshots of the reference sites are third-party copyrighted content, so they are not
committed. The raw outputs (JSON from each source, screenshots, reconstructions) and the
side-by-side images are regenerated locally by `spikes/extract.py` and
`spikes/analyze.py` into `spikes/out/` (git-ignored). Copies of the side-by-side images may
also sit in this folder locally; they are git-ignored too (`docs/m0/*.png`).

Each page was rebuilt from each source and compared with Chromium's screenshot. Images
were copied from the screenshot, so only text, boxes and borders are compared.

- 8x8 = percentage of 8x8 blocks whose mean color differs by more than 24 (lower is
  better; this is the main metric).
- ink recall = percentage of non-white screenshot pixels reproduced (dominated by
  anti-aliasing differences; secondary).
- Vogons was replaced by Discourse (D-007). Discourse was captured with the regular
  Chrome User-Agent; the other four sites with the default headless one.

| site | source | time ms | KB | viewport 8x8 % | full page 8x8 % | viewport ink recall % | text runs drawn |
|---|---|---|---|---|---|---|---|
| wikipedia | domsnapshot | 234.2 | 1704 | 1.23 | 1.43 | 71.73 | 2416 |
|  | jswalker | 295.7 | 804 | 1.24 | 0.71 | 70.65 | 2041 |
|  | layertree | 100.5 | 405 | 25.45 | 28.98 | 58.32 | 0 |
| hn | domsnapshot | 43.4 | 246 | 1.84 | 1.99 | 45.62 | 362 |
|  | jswalker | 50.4 | 150 | 0.07 | 0.09 | 54.75 | 362 |
|  | layertree | 30.4 | 135 | 17.97 | 17.27 | 30.39 | 0 |
| github | domsnapshot | 94.5 | 658 | 1.13 | 0.45 | 75.67 | 383 |
|  | jswalker | 139.6 | 338 | 0.49 | 0.2 | 78.02 | 383 |
|  | layertree | 86.2 | 343 | 26.79 | 13.41 | 66.84 | 0 |
| g1 | domsnapshot | 215.0 | 1694 | 2.21 | 3.9 | 93.62 | 111 |
|  | jswalker | 479.1 | 1042 | 1.65 | 2.69 | 94.33 | 88 |
|  | layertree | 37.9 | 117 | 19.73 | 12.69 | 59.21 | 0 |
| discourse | domsnapshot | 111.9 | 1365 | 3.44 | 1.9 | 70.11 | 164 |
|  | jswalker | 92.2 | 169 | 1.51 | 1.09 | 90.2 | 161 |
|  | layertree | 106.7 | 358 | 54.51 | 13.68 | 7.12 | 0 |


Known artifact of the analyzer: an element with a gradient background is pasted from
the screenshot together with the text on top of it, and that text is then drawn a second
time (seen on the Discourse banner, DOMSnapshot column).
