# D9: page interaction, protocol 0.5 (design)

Status: **design approved with corrections (D-192); protocol draft revised before freezing (D-193); protocol 0.5 frozen in `docs/PROTOCOL.md` with final corrections (D-194); implementation in progress.** The eight decisions of §8 are approved,
subject to the specification corrections listed there. The normative text is `docs/d/D9-PROTOCOL-0.5.md`, with draft
vectors in `protocol/vectors-0.5/`; it is under protocol review. Where this design and that draft differ, the draft
holds. After the review, `docs/PROTOCOL.md` and `protocol/vectors/` change first, and the code follows.

**Origin.** G10 human acceptance (`docs/d/D8-VALIDATION.md` §11.15) found the lack of page interaction more limiting
than expected. D-191 makes I1 to I3 first-release requirements, as a separate milestone before final acceptance.

**Order.** D8.7 corrections C1 to C4 (done, §11.16), then D9, then G10 again (D8.7 A), then D8.8.

## 1. Scope

**In.**
- Buttons and checkboxes (including radio buttons) that the user clicks.
- Text entry in a native dialog, editing an existing value, and form submission.
- Click coordinates and scroll context that match what the user saw.
- Protection against stale interaction targets.
- A full-document refresh after a user interaction, keeping the navigation history and the scroll position where
  appropriate.
- At most one bounded late recapture after a load.

**Out** (D-191):
- incremental patches and continuous refresh;
- drop-down lists (`<select>`);
- password fields over the plaintext channel;
- anything specific to CAPTCHAs or challenges, and interaction inside frames;
- audio and video.

The browser keeps identifying itself honestly (D-007).

## 2. What 0.4 already has

| 0.4 element | Today | Use in 0.5 |
|---|---|---|
| `INTERACTIVE_REGION` kinds 2 BUTTON, 3 TEXT_INPUT, 4 CHECKBOX, 5 SELECT | defined; the server emits LINK only | BUTTON, TEXT_INPUT and CHECKBOX emitted; SELECT not |
| region `flags` (u16) | "0 in this version" | per-kind state (§3.2) |
| region `target_node` (u32) | defined, opaque; the client does not keep it | identifies the element in CLICK and INPUT_TEXT |
| `CLICK` (revision, layer, x, y) | replayed for links only | extended (§3.3) |
| `SCROLL_TO` reason 2 RESTORE | reserved | defined: keep the client's position (§3.5) |
| a new document for the same page (RESIZE) | full document, new revision, no history entry | the same mechanism for refreshes |

The client already sends `CLICK` for any REMOTE_CLICK region, whatever its kind (§9.5, "MAY treat any REMOTE_CLICK
region like a link").

## 3. Protocol changes (0.4 → 0.5)

### 3.1 Version and feature
- **Version 0.5.** The exact-match rule of §6.2 stays: a 0.4 peer is refused at the preamble, with a reason that
  names both versions. There is no dual-version server. No 0.4 client has been released, and the client and server
  ship together. A second wire format in the server and the vectors is not worth its cost.
- **Feature 13, INTERACTION.** It is negotiated in HELLO as every feature. Without it, the server emits LINK regions
  only, as in 0.4. A client may decline it, for example in a profile with too little memory.
  - INPUT_TEXT without the feature is a `PROTOCOL_VIOLATION`, as §3.4 says. An earlier wording here said the
    server ignores it; that contradicted §3.4 and is withdrawn (D-192). A peer that negotiated no interaction has
    no reason to send one, and a silent ignore would hide a client fault.

### 3.2 `INTERACTIVE_REGION` (with INTERACTION)

| kind | emitted for | flags |
|---|---|---|
| 1 LINK | as in 0.4 | 0 |
| 2 BUTTON | `<button>`, `<input type=submit|button|reset|image>`, `<summary>`, `[role=button]`, and elements whose computed `cursor` is `pointer` and are not links (bounded, §3.7) | bit 0 SUBMIT: submits a form (informative) |
| 3 TEXT_INPUT | `<input>` of a text-like type (text, search, email, url, tel, number), and `<textarea>` | bit 0 MULTILINE; bit 1 PASSWORD (§5); bit 2 TRUNCATED: the value sent is shortened |
| 4 CHECKBOX | `<input type=checkbox|radio>` | bit 0 CHECKED; bit 1 RADIO |

- Disabled, read-only, hidden and zero-size controls get no region.
- `target_node`: a nonzero id, unique within the document, that names the element. It is the key for §3.4 and §4.
- The `href` field is renamed `text`:
  - LINK: the URL, as in 0.4 (ascii, at most 1024 bytes);
  - TEXT_INPUT: the field's current value in the session charset, at most 1024 bytes (TRUNCATED flag beyond that);
  - other kinds: empty.
- Control pixels: checkmarks, radio dots and the text inside a field are drawn by Chromium and sent as bitmaps (a
  new bitmap kind, `control`), so the state shown is the browser's. Today these are not drawn at all.

### 3.3 `CLICK` (0x0103), 0.5 layout

The normative layout (34 bytes) adds an interaction number `seq` (D9-PROTOCOL-0.5 §10.3). The table below is the
design as proposed.

| field | type | meaning |
|---|---|---|
| revision | `u32` | the document clicked on (as 0.4) |
| layer_id | `u32` | as 0.4 |
| x, y | `fx`, `fx` | the point in document space (as 0.4) |
| button | `u8` | 0 primary (as 0.4) |
| reserved | `u8` | 0 |
| target_node | `u32` | the region hit, 0 if none (clicks outside regions are not sent, as in 0.4) |
| scroll_x, scroll_y | `fx`, `fx` | the client's scroll position when the user clicked |

The payload grows from 18 to 30 bytes.

### 3.4 `INPUT_TEXT` (0x010D, C → S, feature 13)

The normative layout (D9-PROTOCOL-0.5 §10.10) has `seq` and no scroll position: text entry does not depend on where
the field was shown. The table below is the design as proposed.

| field | type | meaning |
|---|---|---|
| revision | `u32` | the document the field belongs to |
| target_node | `u32` | a TEXT_INPUT region of that document |
| flags | `u8` | bit 0 SUBMIT: press Enter after the text (implicit form submission) |
| reserved | `u8` | 0 |
| scroll_x, scroll_y | `fx`, `fx` | as in CLICK |
| text | `bstr16` | the new value in the session charset, at most 1024 bytes. Without MULTILINE: no control characters. With MULTILINE: line breaks as CR LF, no other control characters |

- The value replaces the field's content.
- Anything else is a `PROTOCOL_VIOLATION`: a longer text, control characters, nonzero reserved bits, or the
  message without the feature.

### 3.5 `SCROLL_TO` reason 2 RESTORE (defined in 0.5)
- Only inside a document, at most one, `x = y = 0`.
- At END_DOCUMENT the client keeps its current scroll position, clamped to the new document's size, instead of going
  to the top.
- The server uses it for the refreshes of §4.3. A refresh therefore never jumps to the top, even when it was not
  asked for (the late recapture).

### 3.6 Stale targets
Superseded by D9-PROTOCOL-0.5 §10.12 (D-192). The review found box membership (item 4) insufficient: an element
covered by another one has the point inside its box but would not receive the click. The normative order is:
check the revision; check the target against the document; then, with nothing in between and immediately before the
dispatch, check the live element, restore the client's scroll, read back the scroll actually reached, and require
the browser's own hit test at that point to return the target or a descendant. Each interaction ends with exactly
one `INTERACTION_RESULT` (§4.5). The proposal as first written follows.

The server acts on a CLICK or an INPUT_TEXT only if all of these hold:
1. its `revision` is the latest document sent (as 0.4 for CLICK);
2. `target_node` names a region of that document whose kind suits the message;
3. the element still exists in the live page and is still enabled;
4. for CLICK, the point still lies in the element's current box at the client's scroll position.

Otherwise:
- nothing is dispatched;
- the server sends a refresh of the page, so the user sees its current state;
- the client's status strip says "The page had changed; nothing was done. Try again."

This replaces the silent ignore of 0.4 for interaction messages. A CLICK on a LINK keeps 0.4's behaviour.

### 3.7 Bounds (server)
- At most 512 non-link regions per document, taken in document order. TEXT_INPUT values at most 16 KiB per document
  in all; beyond that, values are sent empty with TRUNCATED set.
- Regions cost 32 document-cost units each, as every object (§9.8), plus their text length.

## 4. Server behaviour

### 4.1 Replaying a click
1. Check the request (§3.6).
2. Scroll Chromium to the client's `scroll_x`, `scroll_y`, so that fixed and sticky elements stand where the user saw
   them.
3. Dispatch a press and a release at the point minus the scroll (`Input.dispatchMouseEvent`, stable in
   `browser_protocol.json`).

### 4.2 Entering text
1. Check the request (§3.6).
2. Focus the element (`DOM.focus` with the element's backend node id).
3. Select its content, then insert the text with `Input.insertText` (marked experimental in `browser_protocol.json`).
   The fallback is one `Input.dispatchKeyEvent` of type `char` per character.
4. With SUBMIT, an Enter key press and release.
- The field's `maxlength` is respected, because the browser applies it. Password fields are refused (§5).

### 4.3 After an interaction
1. Wait for whichever comes first, bounded by the request's deadline (60 s, unchanged):
   - a navigation: a normal new document, with a history entry and the top or the fragment as today;
   - the page settling: no DOM mutation and no pending image for 500 ms, at most 5 s.
2. Capture again: C1 to C3 apply.
3. If the result differs from the document shown (a content hash of text, geometry and image keys), send a **refresh**:
   - a full document of the same page, with a new revision;
   - no new history entry;
   - `SCROLL_TO RESTORE`.
   - If the URL changed through `history.pushState`, the refresh shows the new URL and adds a history entry. Back then
     reloads the previous URL.
4. If nothing changed, nothing is sent. The status strip says "Done" (the client's own state).

### 4.4 Late recapture (at most one)
- Within 5 s after a document's END_DOCUMENT, the page is checked once.
- If no user interaction has come in, and the page has changed materially (images loaded since, or the text and
  geometry hash differs), the server sends one refresh with `SCROLL_TO RESTORE`.
- Never more than once per load; never after an interaction.

### 4.5 Completion, races and dialogs (added by the review, D-192; revised before freezing, D-193)
The normative rules are in `docs/d/D9-PROTOCOL-0.5.md` §10.11 to §10.14. In short:
- **Completion.** Every CLICK or INPUT_TEXT with INTERACTION ends with one `INTERACTION_RESULT` (0x0209): NO_CHANGE,
  REFRESHED, NAVIGATED, STALE, REFUSED, SUPERSEDED or FAILED. An interaction that changes nothing visible therefore
  still ends explicitly (NO_CHANGE), and the client leaves its waiting state.
- **One at a time.**
  - The client keeps at most one interaction outstanding. A second one before the result is a protocol violation,
    which the server can detect.
  - An interaction that arrives during a load waits for it, then finds a newer document (STALE).
  - The server never stores pending results. The BUSY outcome of the first draft is removed (D-193).
- **Navigation races.** NAVIGATE, BACK, FORWARD, RELOAD or STOP before an interaction's document has begun ends it
  with SUPERSEDED. A begun document is completed and reports normally.
- **Stale revisions.** A CLICK must name the latest document. A text entry may name an older revision of the same page
  load (a refresh may arrive while the dialog is open); it is then checked against the latest document.
- **Open text dialogs.** `BEGIN_DOCUMENT` gains SAME_PAGE.
  - A document of another page load closes the dialog without sending, and so does a refresh in which the field is
    gone or has become a password field, or a disconnect.
  - Otherwise the dialog stays open, and the server decides staleness.
  - Nothing is resent after a reconnect.
- **Bounds.** At most one document per interaction, settling at most 5 s, everything within the request deadline
  (60 s). The late recapture (§4.4) is cancelled by any request and is never repeated.

### 4.6 Capture and interaction scripts
- Interaction reads and writes the live page, so page code must not be able to redefine what the server's scripts
  read.
- The C3 evaluation (`docs/d/D8-VALIDATION.md` §11.16) found isolated-world execution (`Page.createIsolatedWorld`,
  stable) safe and cheap.
- D9 runs all of its scripts there: the capture scripts, and the checks of §3.6. The capture scripts moved there
  with the R1 correction (D-192), before D9.

## 5. Security
- **Plaintext channel (D-140, D-142).** Text entered travels unencrypted on the trusted LAN.
  - Password fields are refused at both ends:
    - the client shows "Password fields are not supported on an unencrypted connection" and opens no dialog;
    - the server refuses INPUT_TEXT to a password element, whatever the client sends.
  - The client's dialog says that text is sent unencrypted whenever the session uses the plaintext transport
    (D9-PROTOCOL-0.5 §10.14; the review made it a requirement on every opening, not only the first).
  - **No password values on the wire.** A PASSWORD region's `text` is always empty; a region that carries one is a
    violation (vector 03_regions_invalid).
- **No entered text in logs.** Neither peer records the text of an INPUT_TEXT or a field value in any log, trace or
  diagnostic; length, `seq`, `target_node` and outcome may be recorded (D9-PROTOCOL-0.5 §10.12 step 8).
- **No credentials by the project.** Nothing is stored. Each session's Chromium profile is temporary, as today.
- **Bounded input.** 1024 bytes per value, strict validation, the 8 KiB output buffer unchanged.
- **Challenges.** No challenge-specific logic. Frames stay unshown, and the user agent stays honest. Generic clicks
  on a page's own (non-frame) controls may let some simple interstitials through; nothing is promised.

## 6. Client (Win32)

**Behaviour.**
- Clicking a BUTTON or CHECKBOX region sends CLICK, with `target_node` and the scroll position.
- Clicking a TEXT_INPUT region opens a modal dialog (`DialogBoxIndirectParamA`, Windows 95):
  - a title, then a single-line or multi-line EDIT holding the current value;
  - buttons OK, Submit and Cancel. OK sends INPUT_TEXT; Submit sends it with SUBMIT; Cancel sends nothing.
  - The EDIT limits the text to 1024 bytes (`EM_LIMITTEXT`). Characters outside windows-1252 cannot be typed on this
    code page.
- A refresh with RESTORE keeps the scroll position. The address bar follows the document's URL, as today.

**Memory (estimates, to be measured in D9).**

| item | cost |
|---|---|
| region records: `flags` and `target_node` now kept | +6 bytes per region (20 → 26 bytes plus text) |
| a page with 200 non-link regions | about +5 KB per document, within the document budget |
| TEXT_INPUT values | at most 16 KiB per document (server bound), within the document budget |
| the dialog | one modal dialog: about 1 KiB of static text and 1 KiB of converted value, plus the USER heap for one dialog and three controls |
| refreshes | as a RESIZE today: with `keep_previous`, two documents at the peak (already accounted, D-073) |
| code | about +6 to 10 KB of executable (estimate) |

No new allocation grows with page size beyond the document budget, which is unchanged.

## 7. Minimum regression plan

**Protocol (vectors first).**
- New vectors:
  - CLICK 0.5;
  - INPUT_TEXT valid and invalid (length, control characters, reserved bits, without the feature);
  - regions with flags and text;
  - SCROLL_TO RESTORE valid and misplaced;
  - feature 13 negotiation;
  - the 0.4 preamble refused.
- The reference decoder and the C library pass all vectors (differential unchanged).

**Server (host, local pages, no live sites).**
- Form page:
  - a text field, a textarea, a checkbox, a radio pair, a submit button, a script button (`cursor: pointer`
    division), a password field;
  - regions and flags as specified;
  - the pixels of each control as a bitmap.
- Click:
  - checkbox toggled, then a refresh with CHECKED and RESTORE;
  - a script button changes the DOM, then one refresh;
  - a button that changes nothing sends nothing.
- Text:
  - INPUT_TEXT with SUBMIT on a GET form reaches the result page (a new history entry; Back returns);
  - a value at 1024 bytes passes and 1025 is a violation;
  - a password target is refused.
- Stale targets: the DOM is changed between the document and the click (element removed or moved, a newer
  revision). Nothing is dispatched; a refresh and the message follow.
- Scroll: a click while scrolled into a page with a fixed header lands on the intended element.
- Late recapture: a page that inserts content 1 s after load gets exactly one refresh; one that keeps mutating also
  gets one.
- `pushState`: the URL and history are updated.
- Deadlines: the 60 s request deadline holds through every interaction.

**Client (host).**
- Region parsing with flags and target nodes.
- The INPUT_TEXT encoder: limits and CR LF.
- RESTORE clamping.
- The dialog's text conversion (a pure function).
- The password refusal message.

**Hardware (P233, after host acceptance).** Short operator-guided checks:
- a search form;
- a checkbox page;
- a page with a fixed header;
- one long session with forms, for memory: heap and GDI back to 0 at exit.

**Re-acceptance.** G10 is repeated with interaction, on the operator's sites.

## 8. Decisions (approved by the operator with corrections, D-192)

Corrections required by the review, and where the draft applies them (D9-PROTOCOL-0.5):
- actual hit-test targets validated after the scroll is restored and immediately before dispatch (§10.12 step 4);
- refresh and navigation races, stale revisions, pending interactions and open text dialogs resolved (§10.11,
  §10.12 steps 1, 2 and 7, §10.14);
- explicit completion for interactions that produce no document change (INTERACTION_RESULT NO_CHANGE, §10.11);
- password values never transmitted, entered text never logged, plaintext input warned about (§9.5, §10.12 step 8,
  §10.14);
- INPUT_TEXT without feature 13 is a violation (§3.1 above, §5.9, vector 11);
- strict input and document budgets (§9.8, §10.10), bounded refreshes (§10.12 step 6, §10.13) and the 486/Win95
  baseline kept.

The decisions, as proposed:
1. Version 0.5 with exact match, no dual-version server (§3.1).
2. Feature 13 INTERACTION.
3. The `cursor: pointer` heuristic for script-driven buttons (§3.2). Without it, many modern controls stay
   unclickable.
4. Refresh semantics: no history entry, except after `pushState`; RESTORE scroll.
5. The late recapture: one, within 5 s, when the change is material.
6. Stale-target behaviour: refuse, refresh, and tell the user (§3.6).
7. Password fields refused at both ends while the channel is plaintext.
8. Native modal dialog for text entry: a native control beyond the address bar, an exception to the out-of-scope
   rule granted by D-191.
