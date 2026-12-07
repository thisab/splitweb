# Mask feasibility study (milestone 2 phase 3, 3.4a)

Experimental and isolated: nothing here is part of the client, the server or the
protocol. Findings: `docs/m2/MASK_STUDY.md`; decision: D-099.

## Files

- `masks.html`: the fixture. Formulas (MathML), icons, a line diagram, a coloured
  chart and a multi-colour flag, and two items over non-flat backgrounds (gradient,
  stripes). All content is written for this project.
- `extract.py`: captures each item twice in Chromium:
  - flattened: the normal screenshot, as checkpoint 3.1 crops it;
  - genuine: the item painted alone over a transparent default background
    (`Emulation.setDefaultBackgroundColorOverride`), giving Chromium's own alpha.

  It compares the masks inferred from the flattened crop with the genuine coverage,
  and writes `MASKS.PAK` (RGB555 crop plus 1-, 2- and 4-bpp masks per item), the
  item PNGs and `REF.JSN`. With `--live URL...` it prints the same statistics for
  `svg, img, canvas, math` elements of live pages and stores nothing.
- `maskcore.c/.h`: portable C89 core: pack parsing, coverage composition (integer
  only), 2x2 dither, the five test backgrounds.
- `maskbench.c`: `MASKBENCH.EXE` for Windows 95 and later. Methods:
  - `rgb`: RGB555 opaque bitmap with `SetDIBitsToDevice`, the client's way;
  - `m1`: 1-bpp mask with `StretchDIBits` and ROP 0xE20746;
  - `m1c`: 1-bpp mask held as a monochrome bitmap, drawn with `BitBlt`;
  - `m2d`: 2-bpp mask dithered to 1 bit;
  - `m2`, `m4`: 2- and 4-bpp software composition through a bounded 32-bit DIB
    section;
  - `m2b`: 2-bpp composed straight into a 32-bit DIB-section band.

  Tests: isolated draws, a full-page scroll in 16-row bands, and fidelity sheets over
  the backgrounds. Output: `MASKB.LOG` and `SH_<method>.BMP`.
- `maskb24.c`: `MASKB24.EXE` (3.4a.3), band formats for a 24-bit display:
  - bands: compatible bitmap, 32-bit DIB section, 24-bit DIB section, and 24-bit
    plain memory put with `SetDIBitsToDevice`;
  - methods: RGB555, 1-bpp, 2-bpp via 32- or 24-bit copies, and 2-bpp composed in the
    band;
  - per band it times fill, content and transfer apart, and validates every item over
    every background in memory;
  - storage: no stdio, no images. It writes only `MASKB24.TXT` (a few KB), once, at the
    end.
- `maskdepth.c`: `MASKDEP.EXE` (3.4a.4), display depths:
  - detects the format from the raw pixels;
  - at 16 bits: 5-5-5 and 5-6-5 DIB bands, native plain memory, a native work area,
    and 24/32-bit bands;
  - at 8 bits: default and halftone palettes, plain and nearest-colour brushes, 8-bit
    and 24-bit DIB bands;
  - at 24/32 bits: a short reference set.

  Per band it times fill, content and transfer apart. It validates in the display's raw
  format, bit for bit where it composes in that format. It writes only `MASKDEP.TXT`,
  once, at the end.
- `palbench.c`: `MASKPAL.EXE` (3.4a.5), palettes and brush colours:
  - at 8 bits: the identity palette of `docs/clients/win32.md` built, realized and
    checked (index `i` on system entry `i`), with each step timed; the workload's
    storage as RGB555, PAL8 and masks; PAL8 copies of the RGB555 items made in memory
    by the server's rule for the stand-in and the identity palettes; scroll timing and
    validation of RGB555, PAL8 with a colour table and with an index table, and 1-bpp
    with palette-index, palette-RGB and plain brushes, with no palette, the identity
    palette, or a shifted palette (the image's palette no longer the realized one);
  - at 16 bits (a separate job): 1-bpp brush colours (plain, nearest, snapped to the
    display's levels by replication and by shifting) on the compatible bitmap and a
    DIB band in the detected format.

  Validation reads raw pixels back from a compatible bitmap. It writes only
  `MASKPAL.TXT`, once, at the end.
- `mock/`: a host mock of the GDI calls `MASKDEP.EXE` and `MASKPAL.EXE` use, with a
  system palette and logical palettes at 8 bits. `make mocktest` runs both programs in
  every display mode they cover under sanitizers, plus negative builds that must be
  caught.
- `hosttest.c`, `check_host.py`: host build of the core, checked bit for bit against
  the Python reference of the same composition.
- `check_exe.py`: imports (Windows 95 list) and instructions (486 + 387) of the exe,
  using the client's checker.
- `analyze.py`: the hardware sheets against the simulation (implementation) and
  against the exact composition of the genuine pixels (fidelity).

## Run

From this directory. Outputs go to `spikes/out/maskbench/`, which is ignored by git.

```sh
../../../.venv/bin/python extract.py ../../out/maskbench
make hosttest
WATCOM=<openwatcom> PATH=<openwatcom>/binl64:$PATH make check
# on the test machine (for example through W9xRunner): MASKBENCH.EXE with MASKS.PAK
# in its working directory; collect MASKB.LOG and SH_*.BMP into RESULTDIR
../../../.venv/bin/python analyze.py ../../out/maskbench RESULTDIR
```

`MASKDEP.EXE` likewise needs only `MASKS.PAK`; about 56 s on the Pentium 233 at 16 bits.
`MASKPAL.EXE` too; about 27 s on the Pentium 233 at 8 bits, 41 s at 16 bits.
`MASKB24.EXE` needs only `MASKS.PAK` in its working directory and runs for about 50 s on
the Pentium 233. `MASKBENCH.EXE` reads and writes only its working directory. It opens a 640x400 window
and runs for about 3 seconds on a Pentium III.
