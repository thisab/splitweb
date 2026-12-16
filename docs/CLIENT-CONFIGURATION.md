# Splitweb Win32 client configuration reference

Authoritative reference for `SPLITWEB.INI` and client startup flags, derived directly from the
Win32 client INI parsers (`client-win32/src/net.c`, `cfgcheck.c`, `doc.c`, `caps.c`, `dlwin.c`,
`main.c`).

> **Maintenance rule:** Any change that adds, removes, renames, or alters the parsing or runtime
> behaviour of a `SPLITWEB.INI` option MUST update this document in the same commit.

## 1. Configuration file location and startup flags

By default, the Win32 client loads `SPLITWEB.INI` from the same directory as `SPLITWEB.EXE`.
Command-line switches (`client-win32/src/main.c`):
- `-i PATH`: load and save settings using `PATH` instead of `<exe-dir>\SPLITWEB.INI`.
- `-m 2|4|8`: force the 2 MiB, 4 MiB, or 8 MiB client profile instead of selecting from physical
  RAM (`P < 12 MiB → 2 MiB`, `P < 24 MiB → 4 MiB`, otherwise `8 MiB`). Note: the `2 MiB` profile
  also forces `PAL8` in network mode regardless of display bit depth (`doc.c`: `pf->mib <= 2 || G.bpp <= 8`).
- `-b BYTES`: override the drawing-buffer cap `draw_cap` (in bytes; default `65536` for 2 MiB,
  `262144` for 4 MiB, `1048576` for 8 MiB).
- `-l`: open logging (`SPLITWEB.LOG` or stdout) and enable D1/D5.3 performance instrumentation. The 32 KiB log
  buffer is committed when logging opens (without it, each line is written at once).
- `-t SCRIPT`: run automated test script `SCRIPT` with logging and performance instrumentation enabled. The
  script engine's workspace (about 93 KiB) is committed when the script starts and released at exit; the
  `dibcheck`/`dibmap` diagnostics commit theirs only while they run (D-163, D-164). A session without `-t` has
  none of it. Test-tool limitation (D-189): at most 16,383 bytes of the script are read. The rest is ignored
  without a warning, so keep scripts below that size.
- Bare argument: initial URL to open at startup.

## 2. Capability negotiation vs local-only settings

- **Negotiated session capabilities (`HELLO` / `LIMITS`):** `[images] ImageBudgetKiB`,
  `DecodeReserveKiB`, `MaxEncodedKiB`, `MaxDecodedKiB`, and `Codecs` alter the image budget,
  `LIMITS`, or `IMAGE_DEFLATE` / `IMAGE_JPEG` feature bits sent in `HELLO` when a new session opens.
  `[images] PixelFormat` selects the `HELLO` pixel format between `RGB565` and `RGB555` on 16 bpp displays.
- **Local-only runtime behaviour:** `[images] JpegIdct`, `JpegUpsampling`, `JpegMmx`,
  `Pal8Map`, `[downloads] autoclose`, and `[network]` endpoint settings do not change `HELLO`
  pixel-format or `LIMITS` values (note: `[network]` changes close the active session and
  reconnect to the new server).

## 3. `[network]` options

Parsed by `config_load()` (`net.c`) at startup and updated by **Settings → Connection**
(`net_apply_settings()`).

### `[network] transport`
- **Type:** String (case-insensitive via `lstrcmpiA`).
- **Accepted values & syntax:** `plaintext`, `none`, or empty.
- **Default / omitted:** Empty (`""`), equivalent to `none` (local fixture mode).
- **Valid range / invalid-value behaviour:** Any non-empty value other than `plaintext` or `none`
  sets `net_refused = 1` and logs/displays an error; there is **no fallback** to another channel.
- **Runtime effect:** `plaintext` enables Winsock 1.1 TCP connections (`PROTOCOL.md` §6.1 trusted-LAN
  mode). `none` or omitted disables network mode (local fixtures only).
- **Interactions:** Requires valid `server` and `port` when `plaintext`.
- **Performance / memory / compatibility / visual quality:** None beyond socket initialization.
- **Restart required:** No when changed via Settings → Connection (closes active connection and
  writes INI); **yes** if edited manually in `SPLITWEB.INI`.
- **Intended role:** Normal operation.

### `[network] server`
- **Type:** String (IPv4 dotted quad or DNS hostname).
- **Accepted values & syntax:** Four decimal octets `0`–`255`, or DNS labels (`A–Z`, `a–z`, `0–9`,
  `-`, 1–63 chars/label, not starting/ending with `-`).
- **Default / omitted:** `"127.0.0.1"`.
- **Valid range / invalid-value behaviour:** Up to `253` bytes (`CFG_SERVER_MAX`); empty or invalid
  syntax sets `net_refused = 1` when `transport=plaintext` (no connection).
- **Runtime effect:** Target Splitweb server host/IP (never a website URL).
- **Interactions:** Ignored unless `transport=plaintext`.
- **Performance / memory / compatibility / visual quality:** Plaintext LAN exposure rule (`docs/SECURITY.md`).
- **Restart required:** No via Settings → Connection; **yes** if edited manually in INI.
- **Intended role:** Normal operation.

### `[network] port`
- **Type:** Unsigned decimal integer (parsed from string by `cfg_check_port`).
- **Accepted values & syntax:** Decimal digits `1`–`65535` (max 5 digits).
- **Units & default / omitted:** TCP port; default `"8091"`.
- **Invalid-value behaviour:** Empty, non-digit, `0`, or `> 65535` sets `net_refused = 1` when
  `transport=plaintext`.
- **Runtime effect:** TCP port on `server`.
- **Interactions:** Ignored unless `transport=plaintext`.
- **Performance / memory / compatibility / visual quality:** None.
- **Restart required:** No via Settings → Connection; **yes** if edited manually in INI.
- **Intended role:** Normal operation.

### `[network] home`
- **Type:** String (URL).
- **Accepted values & syntax:** Any string without ASCII control characters (`< 0x20` or `0x7F`).
- **Default / omitted:** Empty (`""`).
- **Valid range / invalid-value behaviour:** Up to `2048` bytes (`CFG_HOME_MAX`; truncated by the
  `2048`-byte buffer in `GetPrivateProfileStringA`).
- **Runtime effect:** Initial URL opened after startup when no command-line URL is given (or after
  reconnecting from Settings when no URL is currently open).
- **Interactions:** Used in network mode (`transport=plaintext`) or when matching `[fixtures]`.
- **Performance / memory / compatibility / visual quality:** None.
- **Restart required:** No via Settings → Connection; **yes** if edited manually in INI.
- **Intended role:** Normal operation.

## 4. `[images]` budget and codec options

Read once per session inside `caps_compute()` (`doc.c` / `caps.c`) before `HELLO` is built.
Numeric budget keys use `GetPrivateProfileIntA(..., -1, G.ini)` (`CAPS_UNSET = 0xFFFFFFFF`).
Values are **caps only**: `caps_budget_compute()` **never raises** a limit above what Strategy E
computes from available memory (`V_eff`); values above the computed automatic cap are ignored and
logged (`"a value of [images] above the computed one was ignored"`).

### `[images] ImageBudgetKiB`
- **Type:** Unsigned integer (`GetPrivateProfileIntA`).
- **Accepted values & syntax:** Non-negative decimal integer (`>= 0`).
- **Units & default / omitted:** KiB (`1024` bytes); omitted (`-1`) uses Strategy E automatic tier
  selection (`min(0.30 × P, V_eff − O − W − H)`).
- **Valid range & clamping:** Clamped downward by `min(0.30 × P, V_eff − O − W − H)`. If the
  resulting budget `A < 128 KiB` (`CAPS_A_MIN`), `tier = 0` and `A = 0` (`"insufficient memory
  for images: every image is a placeholder"`).
- **Runtime effect:** Caps negotiated `image_budget` (`A`), `library limit`, and Strategy E `L_soft`
  ceiling. Affects `HELLO` `LIMITS`.
- **Interactions:** Caps `DecodeReserveKiB`, `MaxEncodedKiB`, `MaxDecodedKiB`, and `Codecs` tier.
- **Performance / memory / compatibility / visual quality:** Lower values force earlier L1/L2
  evictions and re-decodes (or placeholders when `< 128 KiB`) while bounding client RAM consumption.
- **Restart required:** New session required (re-read on reconnect/new fixture, not mid-session).
- **Intended role:** Advanced tuning, testing, and controlled benchmarking.

### `[images] DecodeReserveKiB`
- **Type:** Unsigned integer (`GetPrivateProfileIntA`).
- **Accepted values & syntax:** Non-negative decimal integer (`>= 0`).
- **Units & default / omitted:** KiB; omitted uses `A / 6` (computed `image_budget / 6`).
- **Valid range & clamping:** Only lowers `reserve`; values `>= A / 6` are ignored. Clamped to
  `<= A`.
- **Runtime effect:** Sets negotiated `decode_reserve` (`R`) in `HELLO` `LIMITS`, guaranteeing
  `U <= A − R`.
- **Interactions:** Tightens `MaxEncodedKiB` if `A − R < MaxEncodedKiB`.
- **Performance / memory / compatibility / visual quality:** Larger `R` reserves more of `A` for
  decoded L1 copies at the expense of L2 encoded capacity.
- **Restart required:** New session required.
- **Intended role:** Advanced tuning / testing.

### `[images] MaxEncodedKiB`
- **Type:** Unsigned integer (`GetPrivateProfileIntA`).
- **Accepted values & syntax:** Non-negative decimal integer (`>= 0`).
- **Units & default / omitted:** KiB; omitted uses `A − R`.
- **Valid range & clamping:** Only lowers `max_encoded`; values `>= A − R` are ignored. Re-clamped
  to `<= A − R`.
- **Runtime effect:** Caps the largest single encoded image resource accepted from the server
  (`HELLO` `LIMITS.max_encoded`).
- **Interactions:** Constrained by `ImageBudgetKiB` and `DecodeReserveKiB`.
- **Performance / memory / compatibility / visual quality:** Smaller values reject large images as
  server placeholders rather than holding large encoded streams in L2.
- **Restart required:** New session required.
- **Intended role:** Advanced tuning / testing.

### `[images] MaxDecodedKiB`
- **Type:** Unsigned integer (`GetPrivateProfileIntA`).
- **Accepted values & syntax:** Non-negative decimal integer (`>= 0`).
- **Units & default / omitted:** KiB; omitted uses `min(floor(A × 15/16), 16384 KiB)` (`CAPS_MAX_DEC = 16 MiB`).
- **Valid range & clamping:** Only lowers `max_decoded`; values above the automatic cap are
  ignored. Clamped to `<= A`.
- **Runtime effect:** Caps the largest single decoded image copy (`HELLO` `LIMITS.max_decoded`).
- **Interactions:** Constrained by `ImageBudgetKiB`.
- **Performance / memory / compatibility / visual quality:** Limits worst-case single-image heap
  allocation and decode latency.
- **Restart required:** New session required.
- **Intended role:** Advanced tuning / testing.

### `[images] Codecs`
- **Type:** Delimited token list (case-insensitive, max 63 bytes read).
- **Accepted values & syntax:** Comma- or whitespace-separated list of `deflate` and/or `jpeg`
  (any case); an **explicitly empty** `Codecs=` requests RAW-only.
- **Default / omitted:** Detected via two-sentinel read (`caps_codecs_setting`); when omitted, allows
  both `deflate` and `jpeg` (subject to Strategy E tier headroom).
- **Invalid-value behaviour:** Unknown tokens (and tokens longer than 7 characters) are silently
  ignored.
- **Runtime effect:** Restricts which codec feature bits (`IMAGE_DEFLATE`, `IMAGE_JPEG`) are
  offered in `HELLO` and changes `W_max` (`384 KiB` if `jpeg` allowed, `48 KiB` if `deflate` only,
  `0` if RAW-only).
- **Interactions:** If `V_eff` cannot fit `W_max = 384 KiB`, `caps_budget_compute` automatically
  falls back to `tier 2` (`DEFLATE` only) even if `jpeg` was allowed.
- **Performance / memory / compatibility / visual quality:** Disabling `jpeg` forces server
  `DEFLATE`/`RAW`, raising bandwidth and L2 usage while eliminating JPEG lossy decode cost.
- **Restart required:** New session required.
- **Intended role:** Advanced tuning / diagnostics / benchmarking.

### `[images] PixelFormat`
- **Type:** Token string (case-insensitive, trimmed).
- **Accepted values:** `auto` (also empty or `default`); `rgb555` (also `555`).
- **Default / omitted:** `auto`.
- **Invalid-value behaviour:** Logs `"images: [images] PixelFormat \"...\" invalid; using default (auto)"` and selects `auto`.
- **Runtime effect:** On a display that is not 8 bpp, `auto` offers `RGB565` in `HELLO` when the band is a verified native 5-6-5 DIB section, and `RGB555` otherwise. Verification runs at every drawing initialisation (two start-up self-tests, `docs/d/D6.1-NATIVE-RENDERING.md` §5): if either fails, the session falls back to `RGB555` and the log names the failing step. A driver that needs the odd-column compensation of §6 there is detected by the second test and the compensation is enabled only then. `rgb555` always offers `RGB555`, the canonical format of earlier versions (the self-tests still run and are logged). 8 bpp displays and low-memory profiles keep `PAL8`; 15, 24 and 32 bpp displays offer `RGB555` (a deliberate decision at 24 bpp: D-160, measured; there is no `rgb888` setting).
- **Interactions:** Both formats are 2 bytes per pixel, so the image budget, `LIMITS` and cache accounting are identical. A change of the display mode (`WM_DISPLAYCHANGE`) re-runs the self-tests but does not change an open session's format: it is still drawn correctly, possibly slower (a `RGB565` session on a display that is no longer 5-6-5 is converted by GDI at each draw); the next connection negotiates the format for the new display.
- **Performance / visual quality:** On a 5-6-5 display `auto` removes GDI's per-pixel 5-5-5 → 5-6-5 conversion: stretched draws 3–10× faster, 1:1 draws equal (P233, §8 of the D6.1 document). Green has 6 bits instead of 5; against `rgb555` a pixel's green differs by at most one 6-bit level (§7.2 there).
- **Restart required:** New session required.
- **Intended role:** `auto` for normal operation; `rgb555` for diagnostics, comparison and as a safe fallback.

## 5. `[images]` JPEG decoder options (local-only)

Read once per session inside `session_new()` (`doc.c`, parsed by `caps.c`). All three trim leading
and trailing ASCII whitespace, are case-insensitive, reject tokens `>= 24` chars, log a warning on
invalid values, and fall back predictably to their defaults (`s2` + `auto`). They do **not** alter
`HELLO`.

### `[images] JpegIdct`
- **Type:** Token string.
- **Accepted values & syntax:**
  - Accurate integer IDCT (`JDCT_ISLOW`): empty, `accurate`, `islow`, `slow`, `default`
  - Fast integer IDCT (`JDCT_IFAST`): `fast`, `ifast`
- **Default / omitted:** `accurate` (`JDCT_ISLOW`, bit `SW_JPEG_FAST_IDCT` clear).
- **Invalid-value behaviour:** Logs `"images: [images] JpegIdct \"...\" invalid; using default (accurate)"` and selects `accurate`.
- **Runtime effect:** Sets `SW_JPEG_FAST_IDCT` on `sw_session_params.jpeg_opts` for libjpeg-turbo.
- **Interactions:** Used with `JpegUpsampling` and `JpegMmx` (both scalar and MMX have `islow` and `ifast`).
- **Performance / memory / compatibility / visual quality:** `fast` gives a small decode speedup on
  scalar/MMX at slightly lower IDCT precision (still within D5 tolerances); `accurate` is default.
- **Restart required:** New session required.
- **Intended role:** Advanced tuning / experimentation.

### `[images] JpegUpsampling`
- **Type:** Token string.
- **Accepted values & syntax:**
  - Merged non-fancy upsampling (`SW_JPEG_NO_FANCY`, `do_fancy_upsampling = FALSE`): empty, `merged`, `no-fancy`, `nofancy`, `fast`, `0`, `default`
  - Fancy chroma upsampling (`do_fancy_upsampling = TRUE`): `fancy`, `1`
- **Default / omitted:** `merged` (`SW_JPEG_NO_FANCY` set, `s2` default).
- **Invalid-value behaviour:** Logs warning and falls back to `merged`.
- **Runtime effect:** Controls `ci->do_fancy_upsampling` for 4:2:0 and 4:2:2 JPEGs.
- **Interactions:** Inert for 4:4:4 and greyscale JPEGs.
- **Performance / memory / compatibility / visual quality:** `merged` saves ~10–28% decode time and
  ~10% workspace (`W`) on subsampled JPEGs with negligible visual difference (D-152).
- **Restart required:** New session required.
- **Intended role:** Advanced tuning / experimentation.

### `[images] JpegMmx`
- **Type:** Token string.
- **Accepted values & syntax:**
  - Automatic CPUID dispatch (`SW_SIMD_AUTO`): empty, `auto`, `1`, `yes`, `on`, `default`
  - Force scalar 486/x87 code (`SW_SIMD_OFF`): `0`, `off`, `no`, `scalar`
- **Default / omitted:** `auto` (`SW_SIMD_AUTO`).
- **Invalid-value behaviour:** Logs warning and falls back to `auto`.
- **Runtime effect:** On `JPEG=turbo-mmx` builds, `auto` probes CPUID (`EFLAGS` ID check + leaf 1
  EDX bit 23 via `sw_cpu_mmx()`) at each decode and selects libjpeg-turbo's original-MMX IDCT,
  upsampling, and YCbCr→RGB routines when present, otherwise scalar. `0`/`off`/`no`/`scalar`
  forces scalar execution even on MMX CPUs. On `JPEG=turbo` and `JPEG=ijg` builds, only scalar
  routines exist regardless of this setting.
- **Interactions:** Applies to libjpeg scanline decoding (`Scan`), not `RGB→PAL8` or `RGB→RGB555`
  row conversion (`sw_conv_row`).
- **Performance / memory / compatibility / visual quality:** On the P233, MMX runs `Scan` ~3×
  faster (`50–58 ms` vs `143–194 ms` for 600×450 JPEG) with bit-for-bit identical output to scalar
  and ~0–1.2 KiB higher workspace alignment (`ALIGN_SIZE=32`).
- **Restart required:** New session required.
- **Intended role:** Diagnostics, benchmarking, and safe scalar fallback.

### `[images] Pal8Map`
- **Type:** Token string (case-insensitive, trimmed).
- **Accepted values & syntax:**
  - Automatic (`SW_PAL8_MAP_AUTO`): empty, `auto`, `default`
  - Eager 32 KiB inverse-colormap LUT (`SW_PAL8_MAP_COMPLETE`): `complete`
  - Lazy 36 KiB per-colour cache (`SW_PAL8_MAP_LAZY`): `lazy`
- **Default / omitted:** `auto` (`SW_PAL8_MAP_AUTO`).
- **Valid range & clamping:** Tokens longer than 23 bytes or unrecognised strings are rejected as invalid.
- **Invalid-value behaviour:** Logs `"images: [images] Pal8Map \"...\" invalid; using default (auto)"` and selects `auto`.
- **Runtime effect:** Sets `sw_session_params.pal8_mode` for `PAL8` JPEG sessions (no effect on `RGB555` or non-JPEG decodes). `auto` uses the `0 B` build-time static LUT if the display palette matches `sw_pal8_standin_rgb` byte-for-byte, or else allocates `32,768 B` (`32 KiB`) and populates all 32,768 RGB555→PAL8 entries eagerly on first JPEG decode via the box-pruned inverse-colormap builder (`sw_pal8_inverse_fill`). `complete` behaves identically to `auto`. `lazy` allocates `36,864 B` (`32 KiB` LUT + `4 KiB` bitset) and fills unseen entries on demand via linear `sw_pal8_nearest` scan.
- **Interactions:** `caps_meta_bytes` always reserves `36,864 B` (charged) when `PAL8` + JPEG is active so switching between `auto`/`complete` and `lazy` stays within `sw_mem.limit`. Only affects JPEG→PAL8 row conversion; `DEFLATE`/`RAW` and lossless UI rendering are untouched.
- **Performance / memory / compatibility / visual quality:** Identical output (exact `PROTOCOL.md` §4.7 nearest-colour mapping, `0` visual difference). `auto`/`complete` uses `4 KiB` less persistent heap (`32,768 B` vs `36,864 B`), eliminates cold-image nearest-colour stalls, and enables the branchless warm conversion path; `lazy` is preserved for diagnostics and before/after benchmarking. Works on all 486DX+ CPUs (scalar integer, no MMX required).
- **Restart required:** New session required.
- **Intended role:** Diagnostics and experimental comparison (`auto` recommended for normal operation).

## 6. `[downloads]` and `[fixtures]` sections

### `[downloads] autoclose`
- **Type:** Boolean integer (`GetPrivateProfileIntA("downloads", "autoclose", 0, G.ini)`).
- **Accepted values & syntax:** `0` (leave download window open) or non-zero (`1` written by the UI
  checkbox to auto-close when complete).
- **Default / omitted:** `0`.
- **Runtime effect:** Sets initial state of the "Close when complete" checkbox in the download
  progress dialog (`dlwin.c`); toggling the checkbox persists `"1"` or `"0"` immediately.
- **Performance / memory / compatibility / visual quality:** None.
- **Restart required:** Re-read each time the download dialog is created (`WM_INITDIALOG`).
- **Intended role:** Normal operation.

### `[fixtures] <name>=<URL> <FILE>`
- **Type:** Section entries read via `GetPrivateProfileSectionA("fixtures", ...)` (`main.c`, max
  `16384`-byte section buffer).
- **Syntax:** `<key>=<url> <relative-file>` (e.g. `s1=http://scene.invalid/s1 S1.BIN`). `<FILE>`
  is resolved relative to `G.ini`'s directory.
- **Default / omitted:** No local fixtures available (`-1`).
- **Runtime effect:** Enables offline local fixture playback when navigating to `<URL>` in non-network
  or test mode (`doc_open`).
- **Intended role:** Offline testing and diagnostics.

## 7. Configuration examples

> **Evidence distinction:** Only the **64 MiB Pentium MMX 233 / Windows 98** configurations below
> have been physically validated (`[hw]`). The **16 MiB, 32 MiB, non-MMX, and Windows 95**
> examples are **illustrative** (`[calc]`) until physically tested in D8.

### A. Normal automatic operation (64 MiB, MMX or non-MMX, 8 bpp or 16 bpp) `[hw on P233]`
```ini
[network]
transport=plaintext
server=192.0.2.10
port=8091

[images]
; Omit budgets to use Strategy E automatic memory selection.
; Omit JpegIdct/JpegUpsampling/JpegMmx to use s2 + CPUID MMX auto-detection.
```
*Note:* On non-MMX CPUs (486DX, Pentium without MMX), `JpegMmx=auto` (or omitted) automatically
uses the scalar 486/x87 decoder via CPUID.

### B. 32 MiB machine (`κ = 1.0`, illustrative) `[calc]`
```ini
[network]
transport=plaintext
server=192.0.2.10
port=8091

[images]
; Strategy E sets κ = 1.0 (P <= 32 MiB) and caps A at <= 0.30 * P (9.6 MiB).
; Leave budgets unset unless bounding cache memory below 0.30 * P:
; ImageBudgetKiB=6144
```

### C. 16 MiB machine (tight memory, illustrative) `[calc]`
```ini
[network]
transport=plaintext
server=192.0.2.10
port=8091

[images]
; Strategy E sets κ = 1.0 and caps A at <= 0.30 * P (4.8 MiB).
; Note: the 2 MiB profile (-m 2, or P < 12 MiB) forces PAL8 even on 16 bpp displays.
; If JPEG decode workspace (384 KiB) exceeds V_eff, Strategy E drops to DEFLATE-only (48 KiB).
```

### D. Forcing scalar decoding on an MMX CPU (diagnostic comparison) `[hw on P233]`
```ini
[network]
transport=plaintext
server=192.0.2.10
port=8091

[images]
JpegMmx=scalar
; Equivalent accepted values: JpegMmx=0, JpegMmx=off, JpegMmx=no
```

### E. Controlled small-budget eviction benchmark (`8 bpp` vs `16 bpp`) `[hw on P233]`
At 8 bpp (`PAL8`, 600×450 copy = `270,000 B`), `ImageBudgetKiB=450` forces eviction between two
600×450 photos (`U ≈ 84 KiB`). At 16 bpp (`RGB555`, 600×450 copy = `540,000 B`), `ImageBudgetKiB=900`
preserves the same single-copy eviction threshold (`U ≈ 56 KiB`):
```ini
[images]
ImageBudgetKiB=450   ; use 900 at 16 bpp RGB555 for 600x450 single-copy eviction
JpegIdct=accurate
JpegUpsampling=merged
JpegMmx=auto
```
Launch with `-i SPLITWEB.INI -t SCRIPT.TXT` (or `-l`) to record `perf-dec:` / `perf-dec-mem:`
telemetry.
