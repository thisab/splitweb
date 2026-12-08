# Milestone 2: browsing server, incremental plan (proposal)

Status: **approved 2026-12-07 as the initial roadmap (D-091); only phase 1 is authorized.**
Each phase is implemented, tested, documented, committed locally and accepted before the
next starts. The plan is not frozen: later phases follow from what real browsing shows.
Milestones 2.5d and 2.6 remain pending; prioritizing the browsing server does not cancel
them.

## Approved decisions (D-091)

- **Shared server code.** The protocol, session, resource management, capability
  adaptation and flow control of the synthetic server move into a shared module
  (`server/swcore/`), used by both servers. There is one implementation of the protocol.
  The synthetic server keeps its behaviour and its tests, and runs without Chromium.
  Refactoring stays proportional to what is actually reused.
- **One Chromium per client session**, with an isolated temporary profile, all its
  processes released when the session ends. Startup, navigation latency and server
  memory are measured. The session does not depend on how browsers are allocated, so a
  shared browser with one context per session can be evaluated later. No pools.
- **Fonts.** Liberation Sans, Serif and Mono are used as metric-compatible substitutes
  for Arial, Times New Roman and Courier New, the server policy of PROTOCOL.md §8.3.
  Positioning accuracy (where each character starts) is distinct from rendering
  fidelity on Windows 98: metric compatibility does not give identical glyph shapes or
  pixels.
- **Characters outside windows-1252** are replaced with `?` in phase 1 and counted;
  bitmap fallback for them belongs to phase 3.
- **Security, mandatory from phase 1.**
  - The browsing server is a controlled development service on the explicitly selected
    plaintext transport, never exposed publicly.
  - No credentials, authenticated browsing or sensitive data before the secure transport.
  - HTTPS certificate verification and Chromium's sandbox stay enabled.
  - Local, private, loopback, link-local, multicast and other non-global destinations
    are refused, also through redirects, DNS resolution, subresources and requests the
    browser makes itself. Checking the first URL alone is not enough.
  - If this cannot be enforced reliably, phase 1 is limited to controlled public test
    destinations, and the remaining limits are documented. No claim of complete
    protection without evidence.
  - Exceptions for local test pages are explicit options, separate from normal operation.
- **No protocol change** without a demonstrated blocking limitation and approval.


Goal: a functional end-to-end browsing MVP. The physical Windows 98 SE Pentium III
client, unchanged where possible, shows real websites fetched over HTTP and HTTPS by a
Splitweb server that drives Chromium.

## 1. Review: what exists

| Area | What exists | Reuse for the browsing server |
|---|---|---|
| Protocol | 1.1 specified (`PROTOCOL.md`), vectors, Python reference encoder/decoder and stream checker (`refclient/splitweb/protocol.py`) | Encoding of every message; `StreamChecker` validates every stream the server produces (milestone 2 acceptance: 0 problems) |
| Synthetic server | `tools/synthetic/server.py`: handshake, 1.0/1.1 negotiation, keepalive, history, Back/Forward/Reload/Stop, CLICK hit-testing, downloads with credit, and `Session.build()`, which adapts a session-independent `Page` (fonts, images, objects) to each client: faces, pixel format and palette, image cache and `FREE_IMAGE`, `max_message`, `document_budget` truncation, width clamping, sticky/stretch features | The session and protocol logic almost as is. A browsing server only has to produce a `Page` from Chromium. Reused by subclassing or a page-provider hook, so the synthetic server and its regressions stay unchanged |
| Extraction (M0) | `spikes/extract.py`, `jswalker.js`, `analyze.py`; D-006 chose **DOMSnapshot** | Playwright/CDP setup, the DOMSnapshot call and its parsing; the walker stays a validation tool (D-047) |
| Text positioning (M2) | `spikes/m2/textval_*.py`: font mapping to Liberation (kerning and ligatures off), the font size quantization model, a stdlib TrueType `hmtx` parser; every clean line within 1/32 px (D-046) | The positioning model and the parser, moved into `server/`; the spikes remain as the re-validation tool for each Chromium version (D-053) |
| Fingerprint (M2) | headless shell vs headed under Xvfb (D-049, D-054) | Execution mode as configuration; headless shell by default for the MVP |
| Client | Win32 client: protocol 1.1, fonts Arial / Times New Roman / Courier New declared SCALABLE in windows-1252 **without advance tables**, links, layers, downloads, test mode with scripts, memory and timing counters | Unchanged for phases 1-5; its test mode drives hardware runs against the real server |
| Environment | `.venv` with Playwright 1.65.3, Chromium 159 (headless shell and full build), Liberation fonts installed; Playwright, Chromium and Pillow listed in `THIRD_PARTY.md` (as spike dependencies) | Same versions; the categories in `THIRD_PARTY.md` change from spike to server |
| Server package | `server/` is empty | Everything below goes there |

**Missing:** everything that turns a live Chromium page into a `Page`: the CDP session
per client, the conversion of DOMSnapshot layout to RECT, TEXT, DRAW_IMAGE, LAYER and
INTERACTIVE_REGION, image capture and transcoding, the windows-1252 conversion and
fallback, mapping clicks and navigation onto Chromium, real downloads, change detection,
the URL policy, process and resource limits, and the startup documentation.

## 2. Decisions to reconsider or take

1. **Server structure.** Reuse the synthetic server's `Session` for the protocol, and add
   a page provider backed by Chromium, instead of writing a second session
   implementation. Phase 1 does it without changing the synthetic server's behaviour,
   proven by its existing checks. A shared `server/core` is extracted only when the
   duplication shows in practice (phase 7 at the latest).
2. **Concurrency.** The synthetic server uses one thread per connection. Playwright's
   sync API is per-thread. For the MVP, each session thread owns its Playwright instance
   and one Chromium: simple, isolated, and costly in memory. Phase 7 measures it and
   decides whether to share a browser with one context per session, or move to asyncio.
3. **Text without client advance tables** (PROTOCOL.md §8.3). The client declares
   Arial, Times New Roman and Courier New without tables. The server maps page fonts to
   Liberation Sans, Serif and Mono, which are designed to be metrically compatible, and
   treats runs as compatible under that documented policy. Explicit advances are always
   sent. This needs its own decision record in phase 1; the measured drift on the real
   client is milestone 2.5d's question.
4. **Characters outside windows-1252.** Phase 1 replaces them with `?` and counts them;
   phase 3 sends such runs as images (bitmap fallback, D-048).
5. **Full-document resend, no scroll reporting** (current out-of-scope rules). Kept for
   the MVP. Phase 4 measures what dynamic pages and lazy loading cost under these rules
   before any protocol change (incremental patches, scroll position) is proposed.
6. **Forms and text input** are out of scope today (AGENTS.md), and 1.1 has no message
   for typed input. Phase 6 needs a decision to bring them in scope, a protocol
   specification first, and a security rule. Until the secure channel exists (milestone
   2.6), no passwords over the plaintext channel.
7. **Security of a server that reaches the internet.** On a LAN, the plaintext server
   becomes a browser any LAN host can drive. From phase 1: loopback by default (as
   today), a URL policy (http and https only; loopback, private, link-local and
   multicast destinations refused unless configured, including after redirects), a fresh
   temporary browser profile per session, no persistent cookies, and no downloads to
   server disk beyond a size cap. Logins and personal accounts stay out until 2.6.
8. **Document width.** 1.0 clamps documents to the viewport width. Chromium's viewport is
   set to the client's, so pages lay out for about 640 px; the server never sends wider
   documents.

## 3. Phases

### Phase 1: one real page on the Windows 98 machine

- **Objective and scope.** A URL typed in the client loads in Chromium on the server
  and is shown on the Pentium III: text, background and border boxes, `<img>` images,
  vertical scrolling. NAVIGATE (typed addresses) and RESIZE only. Links are drawn but
  not clickable yet. Static rendering after load: no updates.
- **Reuse.** The synthetic `Session` (handshake, keepalive, `build()` adaptation,
  truncation, images); `refclient` encoding and `StreamChecker`; the M2 positioning
  model and TrueType parser; the M0 DOMSnapshot code; `encode_pixels` for formats and
  palette.
- **Changes.**
  - `server/`: a page provider. Per session: Playwright and the Chromium headless shell,
    a viewport equal to the client's, and the font-mapping CSS injected before load.
    Navigation waits for `load` plus a short settle time, with a timeout. Then:
    - DOMSnapshot is converted to a `Page`: RECT for backgrounds and borders; TEXT from
      text boxes, with Liberation-derived advances quantized to `fx`; `<img>` boxes
      cropped from a viewport-width screenshot and transcoded; the title; the final URL.
    - Load failures become a simple error document (the URL and the reason as text).
  - Server options:
    - `--plaintext`, `--host` and `--port` as the synthetic server (8091);
    - `--url-policy`, for tests on loopback pages;
    - `--chromium` (headless shell / headed).
  - Logging per request: load time, conversion time, objects, bytes, characters
    replaced, images, truncation.
  - Documentation from the start:
    - `server/README.md`: dependencies, install, start, configuration, limits;
    - `docs/RUNNING.md` updated, showing both servers side by side;
    - `server/requirements.txt` with pinned versions;
    - `THIRD_PARTY.md` categories;
    - a decision record for 2.1-2.4 and 2.7.
- **Dependencies and risks.** Chromium memory on the server is not a risk for one
  client. Main risk: text fidelity on real pages. Fonts the mapping misses, and
  characters outside windows-1252, show as `?` in this phase. Risk: large pages exceed
  the client's `document_budget`, so they are truncated (already supported). Network
  access from the server host is needed for real sites, not for tests.
- **Automated tests.**
  - Local HTML test pages in `server/tests/pages/` (text in each mapped family, sizes,
    bold and italic, boxes, borders, images, a page taller than the budget), served by a
    local HTTP server. The server's stream for each is checked by `StreamChecker`
    (0 problems).
  - The text positions in each test page's stream are compared with the walker's
    (the M2 tool): drift ≤ 1/2 px.
  - Unit tests of the URL policy, of the windows-1252 conversion, and of `Page`
    construction from a stored DOMSnapshot of a local test page.
  - The synthetic server's checks and `refclient` tests unchanged and passing.
  - Optional, network-dependent and not in the default run: the five reference sites,
    checker 0 problems (milestone 2's acceptance criterion).
- **Manual acceptance.** On the Pentium III, starting from `docs/RUNNING.md`:
  - `en.wikipedia.org/wiki/Intel_80486` and `news.ycombinator.com`, typed in the address
    bar, are shown legibly: text in the right places, boxes, images; scrolling works.
  - A third site of the user's choice loads, or fails with a readable error document.
  - Hardware test-mode runs on the local test pages pass, with heap and GDI objects
    back to 0.
- **Expected limitations.**
  - No link clicks, Back or Forward, and no dynamic updates.
  - `?` for characters outside windows-1252; CSS background images, SVG, canvas and
    video not shown.
  - Fixed and sticky elements drawn as ordinary content.
  - Pages laid out at the client's viewport width (mobile layouts on narrow viewports).
  - One Chromium per session.

### Phase 2: links, history and redirects

- **Objective and scope.** Navigation by clicking.
  - LINK regions, one per line box, each with its target node.
  - CLICK becomes a real click in Chromium at the document coordinates (so script links
    work too), followed by a wait for navigation or a settle time.
  - BACK, FORWARD, RELOAD and STOP map to Chromium's history and loading.
  - Redirects (HTTP, meta refresh, script) announce the final URL.
  - `target=_blank` and `window.open` open in the same page.
  - Non-HTTP schemes are refused with a message.
- **Reuse.** Phase 1; the synthetic server's history semantics and 1.1 controls; the
  client unchanged.
- **Changes.**
  - Region extraction from DOMSnapshot (anchors, `href`, link line boxes).
  - The mapping from CLICK to `Input.dispatchMouseEvent` (checked against
    `browser_protocol.json`).
  - Navigation tracking with popup handling.
  - The URL policy re-applied after each redirect.
- **Risks.** Clicks that start no navigation but change the page: these need phase 4's
  re-snapshot, and phase 2 re-sends after a settle time. History differences between
  Chromium and the protocol's model.
- **Automated tests.**
  - Local pages with links, a redirect chain, a meta refresh, a script navigation and a
    blocked target. Checked by `check.py`-style action scripts against the real server:
    expected final URLs and documents, checker 0 problems.
- **Manual acceptance.**
  - Follow links across several Wikipedia articles and HN pages.
  - Back, Forward, Reload and Stop behave as with the synthetic server.
  - An HTTP URL that redirects to HTTPS shows the final address.
- **Limitations.** Same as phase 1, plus: no hover, no keyboard navigation of links.

### Phase 3: fidelity (images, fallback, layers)

- **Objective and scope.**
  - Bitmap fallback for what TEXT cannot draw: characters outside windows-1252, shaping
    and complex scripts, transforms, small caps, and the other runs D-048 lists.
  - CSS background images, SVG, canvas and video posters as images.
  - FIXED and STICKY layers.
  - Hidden text dropped (D-048).
  - Font mapping applied in shadow roots and to late content.
  - Native text coverage and fallback rates reported (D-053).
- **Reuse.** The M0 analyzer's comparison method (reconstruction against a screenshot)
  as an automated fidelity metric; image transcoding from phase 1.
- **Changes.**
  - Element-level screenshot crops, with text hidden when an element's text is sent as
    TEXT (avoids double drawing, the M0 artifact).
  - A layer classification from computed styles.
  - Per-page fallback statistics in the log.
- **Risks.**
  - Bitmap volume against the client's image cache and the link speed: the cache
    already bounds it, but a heavily graphical page may degrade to omitted images.
  - Screenshot cost per page on the server.
- **Automated tests.**
  - Test pages for each fallback case; reconstruction against the screenshot under a
    threshold (8×8 metric of M0).
  - Layer pages checked by the checker and by client hardware shots (existing probe
    tooling).
- **Manual acceptance.**
  - The five reference sites are recognisably the same as in a modern browser at the
    same width.
  - Non-Latin text (for example a Portuguese page with accents shows text; a Japanese
    page shows images).
  - Sticky headers stay in place.
- **Limitations.** Text in images is not selectable; animations show one frame.

### Phase 4: dynamic content

- **Objective and scope.**
  - Pages built by JavaScript are captured when they are ready: load, then network quiet
    or a bounded wait.
  - Lazy content is triggered by scrolling the server's page before capture.
  - Changes after the first document (timers, late requests) are detected (DOM mutation
    count, or layout hash) and the whole document is resent, rate-limited.
- **Reuse.** Revisions and full-document resend as specified; the client's handling of
  new revisions.
- **Changes.**
  - Wait strategy and its configuration.
  - Server-side pre-scroll.
  - Change detection and resend policy.
  - Measurement of resend bytes and frequency.
- **Risks.**
  - This is where "full resend, no scroll reporting" may prove too costly (bandwidth,
    client repaint) or too incomplete (virtualized lists). The phase ends with a measured
    recommendation: keep, or specify incremental updates or scroll reporting for a
    later protocol version.
  - Pages that never settle.
- **Automated tests.** Local pages that render by script, load lazily, change on a
  timer, and never settle; expected document counts and contents.
- **Manual acceptance.**
  - g1.globo.com and meta.discourse.org show their main content.
  - A page with a clock or ticker updates without disrupting scrolling on the client.
- **Limitations.** Updates replace the whole document (scroll position kept by the
  client); virtualized lists may remain partial.

### Phase 5: real downloads

- **Objective and scope.**
  - Links and redirects that lead to a file become a DOWNLOAD_OFFER: name from
    Content-Disposition or the URL, size when known.
  - Accepted files are streamed with the client's credit, cancelled or failed as
    specified.
  - Browsing continues during the download.
- **Reuse.** The protocol 1.1 download flow and the synthetic server's credit logic; the
  client's download window, unchanged.
- **Changes.**
  - Interception of Chromium downloads (CDP `Browser.setDownloadBehavior` and download
    events, checked against the protocol definition), or a direct fetch by the server.
  - A server-side size cap and temporary storage, deleted at the end.
  - Navigation that started a download keeps the shown document.
- **Risks.**
  - Chromium writes to disk before the client accepts. Disk use is bounded by the cap and
    one download at a time. Downloads that need cookies or POST.
- **Automated tests.**
  - Local server responses: known and unknown size, attachment names, a failure mid-way,
    a cancel, a page requested during a download. CRC checked at both ends, as in
    phase C.
- **Manual acceptance.**
  - Download a real file (for example a small archive from a project's release page) to
    the Windows 98 machine. Open it there.
  - Browse while a larger file downloads.
- **Limitations.** One download at a time (protocol); no resume.

### Phase 6: forms and input (needs a scope decision and a protocol change)

- **Objective and scope.**
  - Text fields, buttons, checkboxes and selects, and submitting forms.
  - Search boxes are the first target (Wikipedia search, HN search).
- **Reuse.**
  - INTERACTIVE_REGION kinds BUTTON, TEXT_INPUT, CHECKBOX and SELECT are already defined.
  - CLICK covers buttons and checkboxes.
- **Changes.**
  - Specification first:
    - a 1.2 message for text entry: the value of a field, sent on Enter or on leaving
      it, not per keystroke;
    - the options of a select;
    - vectors and the reference.
  - Client: native EDIT and COMBOBOX controls over the regions, or a field dialog as a
    first step.
  - Server: setting values with the DOM and with input events.
- **Risks.**
  - A protocol change, client work, and security: password fields refused, or replaced
    by a warning, until the secure channel exists.
  - This phase overlaps milestone 4 (full Win32 client); the boundary is decided before
    it starts.
- **Automated tests.**
  - New vectors.
  - Local form pages with GET and POST, checked end to end with the checker.
- **Manual acceptance.** Search Wikipedia from the Windows 98 machine; submit a simple
  form.
- **Limitations.** No rich editors or contenteditable; no file upload.

### Phase 7: sessions and resources

- **Objective and scope.**
  - Several clients at once.
  - Limits: sessions, Chromium memory, page and navigation time, download storage.
  - Idle cleanup.
  - Recovery from a Chromium crash: an error document, a new browser.
  - Profile policy: ephemeral by default; a persistent profile only as an explicit
    option, documented as sensitive.
- **Reuse.** `--max-sessions` and SERVER_BUSY from the synthetic server.
- **Changes.**
  - Decide between one browser per session and one browser with a context per session,
    from phase 1-6 measurements.
  - Watchdogs; a shared `server/core` if the duplication with the synthetic server is
    real.
- **Risks.** Server memory grows with sessions; Chromium hangs.
- **Automated tests.**
  - Concurrent sessions with the checker.
  - A killed Chromium process, a hung page, the limits reached.
- **Manual acceptance.** Two clients (the Pentium III and a host-side client) browse at
  once; the server recovers from a killed browser.
- **Limitations.** Determined by the chosen limits, documented.

### Phase 8: measurement

- **Objective and scope.** For the reference sites on the Pentium III, recorded in
  `docs/BENCHMARKS.md` (and feeding milestone 5):
  - time from navigation or click to repaint;
  - bytes per navigation;
  - share of area sent as bitmaps;
  - peak client memory;
  - responsiveness during load and downloads;
  - server CPU and memory per session.
- **Reuse.**
  - Server per-request logs from phase 1.
  - The client's test-mode `mem` and `netstats`.
  - The existing benchmark format.
- **Changes.**
  - A measurement script that drives the hardware client through W9xRunner over a fixed
    URL list, and collects server and client figures.
- **Risks.** Real sites change daily: results are dated and not reproducible exactly.
- **Automated tests.** The measurement script itself, run against local pages
  (deterministic).
- **Manual acceptance.** A dated benchmark section reviewed by the user.
- **Limitations.** One machine; Windows 95 and 486 remain milestone 2.5d's questions.

## 4. Order and gates

Phases 1 → 2 → 3 → 4 give a usable read-only browser. Phase 5 can move before 3 or 4 if
real downloads become the priority. Phase 6 waits for its scope decision and protocol
1.2. Phases 7 and 8 run after the MVP is usable; parts of 8 (per-request logs) start in
phase 1. Each phase ends with hardware results, documentation, local commits and an
explicit acceptance; the plan is revised from what the previous phase found.
