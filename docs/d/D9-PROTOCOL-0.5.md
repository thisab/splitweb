# Protocol 0.5: normative changes for page interaction (draft for protocol review)

Status: **draft, for protocol review; not in force; not implemented** (D-192). `docs/PROTOCOL.md` still defines 0.4,
and every implementation is 0.4.

- **How it is applied.** Each section below replaces, or adds, the `docs/PROTOCOL.md` section it names. After review,
  the sections are merged into PROTOCOL.md and the draft vectors in `protocol/vectors-0.5/` join `protocol/vectors/`.
  Then the implementation follows. Everything not named here is unchanged from 0.4.
- **Design and rationale:** `docs/d/D9-INTERACTION.md`.
- **Conventions:** those of PROTOCOL.md §0. MUST, MUST NOT, SHOULD and MAY are normative.

## Changes to §6.2 Versions

The first line becomes: "The protocol version is `major.minor`. This document defines **0.5**." The rules are
unchanged:
- **exact match**, so a 0.5 server refuses a 0.4 client at the preamble, with status 1 and a reason that names both
  versions (vector 01);
- no negotiation of a lower version;
- no dual-version peer.

## Changes to §5.9 FEATURES

One row is added; the reserved range becomes 14–0x6FFF.

| id | Name | When enabled |
|---|---|---|
| 13 | INTERACTION | §9.5 regions of every kind; `INPUT_TEXT` (§10.10); `INTERACTION_RESULT` (§10.11); interaction processing (§10.12); the late recapture (§10.13) |

- INTERACTION has no dependency.
- Without it, a session behaves as in 0.4: LINK regions only, and `CLICK` follows links. The only difference is the
  0.5 `CLICK` layout (§10.3), which is the same with or without the feature.

## Changes to §7.3 Message table

Two rows are added:

| Opcode | Name | Direction | Section |
|---|---|---|---|
| 0x010D | INPUT_TEXT | C → S, feature 13 | §10.10 |
| 0x0209 | INTERACTION_RESULT | S → C, feature 13 | §10.11 |

- A message of feature 13 in a session without it is a fatal `PROTOCOL_VIOLATION`, as for every feature message
  (§7.1).
- `INTERACTION_RESULT` appears only outside a document. §9.1's list of messages allowed outside a document gains it.

## Replacement of §9.5 Interactive regions

**INTERACTIVE_REGION** (`0x0304`): an invisible area the user can act on, independent of how the element is drawn.

| Field | Type | Meaning |
|---|---|---|
| header | | §9.2 |
| bounds | `fxrect` | one rectangle. An element that wraps sends one region per line box |
| kind | `u8` | 1 LINK, 2 BUTTON, 3 TEXT_INPUT, 4 CHECKBOX, 5 SELECT; 0 invalid; 6–0x7F reserved; 0x80–0xFF experimental |
| action | `u8` | 1 REMOTE_CLICK, 2 TEXT_ENTRY; 0 invalid; 3–0xFF reserved |
| flags | `u16` | per kind, below |
| target_node | `u32` | the element's id (below); 0 = none |
| text | `bstr16` | per kind, below. Called `href` in 0.4 |

**Per kind:**

| kind | action | flags (others 0) | text |
|---|---|---|---|
| LINK | REMOTE_CLICK | none | the URL for display, ascii, at most 1024 bytes (as 0.4) |
| BUTTON | REMOTE_CLICK | bit 0 SUBMIT: the button submits a form (informative) | empty |
| CHECKBOX | REMOTE_CLICK | bit 0 CHECKED; bit 1 RADIO | empty |
| TEXT_INPUT | TEXT_ENTRY | bit 0 MULTILINE; bit 1 PASSWORD; bit 2 TRUNCATED; bit 3 LOSSY | the field's current value in the session charset, at most 1024 bytes; **empty if PASSWORD** |
| SELECT | REMOTE_CLICK | none | empty. Not sent by 0.5 servers; accepted by clients |

**target_node:**
- With INTERACTION, every region has a non-zero `target_node`. Without it, the rules are those of 0.4.
- Within a session, a `target_node` value names one element of one page load. A refresh of that page (§10.12, §10.13)
  keeps the value for the same element. The server never reuses a value for another element within the session.
- Every region of one element (several line boxes) has the same `target_node`.

**TEXT_INPUT values:**
- **TRUNCATED:** the value was longer than 1024 bytes. `text` holds its first 1024 bytes.
- **LOSSY:** the value has characters the session charset cannot represent. They are replaced by `?`.
- The values of one document total at most 16384 bytes. Beyond that, the server sends empty values with TRUNCATED
  set.
- **PASSWORD:** `text` MUST be empty. A password value is never transmitted.

**Violations:**
- a reserved kind, action or flag bit;
- an action that does not match the kind as the table says (except experimental kinds);
- non-empty `text` for BUTTON, CHECKBOX or SELECT;
- non-empty `text` with PASSWORD;
- more than 1024 bytes of `text`;
- LINK `text` that is not ascii;
- with INTERACTION, `target_node` 0;
- without INTERACTION, a kind other than LINK.

**Other rules:**
- Clients MUST accept every defined kind.
- REMOTE_CLICK: a click inside the region is sent as `CLICK` (§10.3).
- TEXT_ENTRY: a click opens the client's text entry (§10.14). It is never sent as `CLICK`.
- When an element is drawn as an image, its regions and its descendants' regions are still sent, above the image in
  paint order (as 0.4).

## Change to §9.8 Document cost

The INTERACTIVE_REGION row becomes: "+ length of `text`". The 32 per object is unchanged.

## Replacement of §10.3 CLICK

**CLICK** (`0x0103`, C → S), 34 bytes:

| Field | Type | Meaning |
|---|---|---|
| revision | `u32` | the document the user clicked on |
| layer_id | `u32` | 0 = document, or the `LAYER` hit |
| x, y | `fx`, `fx` | the point in document space, computed with that layer's mapping (§9.6) |
| button | `u8` | 0 primary; others reserved |
| flags | `u8` | 0 |
| seq | `u32` | with INTERACTION: the interaction's number (§10.11); without it, 0 |
| target_node | `u32` | the `target_node` of the region hit (0 without INTERACTION) |
| scroll_x, scroll_y | `fx`, `fx` | the client's scroll position of the document when the user clicked, ≥ 0 |

**Violations:**
- a reserved button or flag bit;
- negative scroll;
- with INTERACTION, `seq` that is 0 or not greater than the `seq` of the previous valid `CLICK` or `INPUT_TEXT` of
  the session (a message that is a violation does not count);
- without INTERACTION, a non-zero `seq` or `target_node`;
- a truncated or over-long payload.

**Without INTERACTION:** the server ignores a click whose revision is not the latest document it sent. Otherwise it
replays the click and, if a navigation results, sends the new document (as 0.4, with the scroll context of §10.12
step 4).

**With INTERACTION:** §10.12.

## New §10.10 INPUT_TEXT

**INPUT_TEXT** (`0x010D`, C → S, feature 13): text entered for one TEXT_INPUT region.

| Field | Type | Meaning |
|---|---|---|
| revision | `u32` | the document whose region the user edited |
| seq | `u32` | the interaction's number (§10.11) |
| target_node | `u32` | that region's `target_node` |
| flags | `u8` | bit 0 SUBMIT: submit the field's form after the text (§10.12) |
| reserved | `u8` | 0 |
| text | `bstr16` (charset) | the field's new value, at most 1024 bytes |

The payload is 16 bytes plus the length of `text`.

**text:**
- No byte below 0x20 and no 0x7F, except CR LF pairs (0x0D 0x0A), which are line breaks.
- A CR without LF, or an LF without CR, is not allowed.
- Whether the field accepts line breaks is checked by the server (§10.12), not by the decoder.

**Violations:**
- `text` over 1024 bytes;
- a forbidden byte, or an unpaired CR or LF;
- reserved flag bits or a non-zero reserved byte;
- `seq` that is 0 or not greater than the `seq` of the previous valid `CLICK` or `INPUT_TEXT` of the session;
- `target_node` 0;
- a truncated or over-long payload;
- the message without INTERACTION.

## New §10.11 INTERACTION_RESULT

**INTERACTION_RESULT** (`0x0209`, S → C, feature 13): the end of one interaction. 10 bytes.

| Field | Type | Meaning |
|---|---|---|
| seq | `u32` | the `seq` of the `CLICK` or `INPUT_TEXT` it ends |
| outcome | `u8` | below |
| flags | `u8` | 0 |
| revision | `u32` | the latest document after the interaction (equal to the previous one if nothing was sent) |

| outcome | Name | Meaning |
|---|---|---|
| 0 | NO_CHANGE | dispatched; the page settled, and nothing visible differs from the document shown |
| 1 | REFRESHED | dispatched; a refresh of the same page was sent (`revision`) |
| 2 | NAVIGATED | dispatched; it led to a navigation, and its document was sent (`revision`) |
| 3 | STALE | not dispatched: the target is not as the client showed it. If the client's revision was the latest, a refresh was sent first (`revision`) |
| 4 | REFUSED | not dispatched: the target does not accept it (a password field, a disabled control, a kind that does not match, a line break for a single-line field, SUBMIT for a multi-line field) |
| 5 | BUSY | not dispatched: a load or another interaction was in progress |
| 6 | SUPERSEDED | its processing was ended by a later `NAVIGATE`, `BACK`, `FORWARD`, `RELOAD` or `STOP`; it may have been dispatched; no document is sent for it |
| 7 | FAILED | dispatched; the page did not settle, or its document could not be made, within the deadline. An `ERROR` may precede |

**Rules:**
- **Exactly one per interaction.** Every `CLICK` and `INPUT_TEXT` of a session with INTERACTION receives exactly one
  `INTERACTION_RESULT`, in the order the requests were received. A BUSY result is sent in its turn: after the
  result of every interaction received before it, and never inside a document.
- **After its documents.** It is sent after the `END_DOCUMENT` of the document it reports, if any. It never appears
  inside a document.
- **Bounded time.** It is sent within the request deadline the server applies to a load (60 s in the reference
  server), or SUPERSEDED earlier.
- **Violations:**
  - an `INTERACTION_RESULT` inside a document;
  - a reserved outcome or flag bit;
  - `seq` 0, or not greater than the `seq` of the previous valid result of the session;
  - the message without INTERACTION.
- A client also treats as a violation a result for a `seq` it did not send or has no outstanding interaction for.
  Only the client can check this.
- **The client:**
  - keeps at most one interaction outstanding: from sending it until its result;
  - MUST NOT send another `CLICK` or `INPUT_TEXT` meanwhile, and the server answers BUSY to one that arrives anyway;
  - MAY send `NAVIGATE`, `BACK`, `FORWARD`, `RELOAD` or `STOP` at any time;
  - forgets an outstanding interaction when the connection closes.

## New §10.12 Interaction processing (server, normative)

The server handles one request at a time. With INTERACTION, a `CLICK` or `INPUT_TEXT` is processed as follows.

**1. Admission.**
- If a load, another interaction, or a refresh is in progress, the answer is BUSY. Nothing else happens.
- A pending late recapture (§10.13) is cancelled.

**2. Revision.**
- A `CLICK` MUST name the latest completed document. Otherwise the answer is STALE, with no refresh: a newer document
  was already sent.
- An `INPUT_TEXT` MAY name an older revision of the same page load, so that a text dialog stays usable across a
  refresh. It is then checked against the latest document instead: the latest document must have a TEXT_INPUT
  region with that `target_node`.
  - Otherwise the answer is STALE, with no refresh.
  - A revision of another page load is always STALE.

**3. Target, against the document.**
- `target_node` MUST name a region of that document, of a kind the message suits:
  - `CLICK`: LINK, BUTTON or CHECKBOX;
  - `INPUT_TEXT`: TEXT_INPUT.
- For a `CLICK`, the point MUST lie inside one of that element's regions, in the layer given.
- Otherwise the answer is REFUSED.

**4. Target, against the live page, then the actual hit target**, in this order, with no other work in between, and
immediately before the dispatch:
1. The element still exists, is connected, and has the same kind. A checkbox is still a checkbox.
2. The element is not disabled. For `INPUT_TEXT` it is not read-only, and it is **not a password field at this
   moment**, whatever its region said. Otherwise the answer is REFUSED.
3. *`CLICK` only:*
   1. The browser is scrolled to the client's `scroll_x`, `scroll_y`, and the scroll actually reached is read back.
      If it differs by more than 1 px on either axis, the answer is STALE.
   2. The viewport point is computed from the layer, the point and the scroll actually reached. It must lie inside
      the viewport.
   3. **Hit test.** The browser's own hit test at that viewport point (the topmost element that receives pointer
      events) MUST be the target element or a descendant of it, in the composed tree. A target that has merely
      the point inside its box, but is covered by another element, fails.
4. *`INPUT_TEXT` only:*
   - with a line break, the element MUST be multi-line;
   - with SUBMIT, it MUST be single-line.
   - Otherwise the answer is REFUSED.
- Any other failure in this step is STALE. With STALE, the server sends a refresh (§10.12.6) first, so the client
  sees the page as it is.

**5. Dispatch.**
- `CLICK`: a primary button press and release at the viewport point.
- `INPUT_TEXT`:
  - focus the element, replace its whole value with `text`, firing the input events a user's typing fires;
  - with SUBMIT, an Enter key press and release.

**6. Completion.**
- **Navigation.** If the dispatch starts a navigation, the result is a new document (with its usual history entry,
  INITIAL or top), then NAVIGATED.
- **Otherwise, the page settles:** no layout or DOM change for 500 ms, at most 5 s.
- **Refresh.** The page is then captured again and compared with the document shown. If anything visible differs,
  the server sends a **refresh**, then REFRESHED:
  - a full document of the same page, with a new revision;
  - the same `target_node` values for the same elements;
  - a `SCROLL_TO` RESTORE inside it;
  - no new history entry, unless the page itself added one (`history.pushState`), which `BEGIN_DOCUMENT.url` then
    shows.
- **No change.** If nothing visible differs, nothing is sent, then NO_CHANGE.
- A page that has not settled after 5 s is captured as it is.
- At most one document is sent per interaction. The server never refreshes continuously.

**7. Superseding.**
- `NAVIGATE`, `BACK`, `FORWARD`, `RELOAD` or `STOP`, received during steps 5 and 6, ends the interaction with
  SUPERSEDED, then is processed.
- A refresh being built is abandoned, as a load is (§10.7).

**8. Logging.** Neither peer records the `text` of an `INPUT_TEXT`, or a TEXT_INPUT value, in any log, trace or
diagnostic. Its length, `seq`, `target_node` and outcome may be recorded.

## Change to §10.9 SCROLL_TO: reason 2 RESTORE

The reason row becomes "0 INITIAL, 1 FRAGMENT, 2 RESTORE; others reserved".

**RESTORE:**
- appears only inside a document, with `revision` equal to that document's;
- `x` = `y` = 0, `flags` 0 and `url` empty;
- at most one `SCROLL_TO` of any reason per document. INITIAL and RESTORE exclude each other;
- the client applies it at `END_DOCUMENT`: it keeps the scroll position it had, clamped to the new document as
  §10.9 says, instead of going to the top. A client that renders progressively MAY apply it earlier.

The servers send RESTORE only in refreshes (§10.12, §10.13).

**Violations, in addition to §10.9:**
- RESTORE outside a document;
- RESTORE with a non-zero `x` or `y`;
- RESTORE with flags or a `url`;
- a second `SCROLL_TO` in one document.

## New §10.13 Late recapture (feature 13)

After a document made by a load, the server MAY check the page **once**, at most 5 s after that document's
`END_DOCUMENT`. It then sends one refresh (§10.12.6) if all of these hold:
- the page changed visibly, for example images that loaded since, or text added;
- no request has been received since the document;
- the session is otherwise idle.

Then:
- **No result message.** It is not an interaction: no `INTERACTION_RESULT` is sent for it.
- **At most one** per load. Never after an interaction's document, and never repeated.
- **Cancelled** by any request the client sends, and abandoned like a load if one arrives while it is being built.

## New §10.14 Client behaviour for interaction (normative where marked)

**Text entry.**
- The client opens a modal text entry for a TEXT_ENTRY region, showing:
  - the region's `text`;
  - when the session uses the plaintext transport (§6.1), a visible notice that the text is sent **unencrypted**
    to the Splitweb server (MUST);
  - when TRUNCATED or LOSSY, a notice that sending replaces the whole value, including what could not be shown
    (MUST).
- **Password fields.** For PASSWORD, the client MUST NOT open the entry, and MUST NOT send `INPUT_TEXT`. It says that
  password fields are not supported.
- **Limits.** The entry accepts at most 1024 bytes in the session charset. Single-line entries accept no line break.
- **When the user confirms,** the client sends `INPUT_TEXT` with the revision the entry was opened on, after any
  outstanding interaction has ended.
- **A document that arrives while the entry is open** does not close it. The server decides staleness (§10.12 step 2).

**Outstanding interaction.**
- The client shows that an interaction is outstanding (its status text).
- It does not send another one until its `INTERACTION_RESULT` arrives (§10.11).

**Logging.** The client records no entered text and no TEXT_INPUT value (§10.12 step 8).

**Storage.**
- A region now keeps its `flags` and `target_node`: 6 more bytes per region in the reference client.
- Its `text` is counted in the document cost (§9.8), so the document budget bounds it as before.

## Vectors (draft, `protocol/vectors-0.5/`)

Draft vectors are `.vec` sources and assembled `.bin` streams. Their expectations (`EXPECTED.md` there) are hand-derived
from this draft; once a reference decoder implements 0.5, the `.txt` files are generated and reviewed as usual.

| Vector | Checks |
|---|---|
| 01_version_0.4_refused | a 0.5 server refuses a 0.4 client, reason naming both versions |
| 02_regions_interaction | every region kind with flags, ids and values; PASSWORD with empty text |
| 03_regions_invalid | PASSWORD with text, BUTTON with text, value over 1024 bytes, reserved flags, kind/action mismatch, id 0 |
| 04_click | 0.5 CLICKs in the document and in a layer, with scroll and increasing seq |
| 05_click_invalid | seq not increasing, seq 0, reserved flags, negative scroll, short payload |
| 06_input_text | single-line, SUBMIT, multi-line with CR LF, empty value |
| 07_input_text_invalid | 1025 bytes, control byte, lone LF, lone CR, DEL, reserved bits, target 0, seq not increasing |
| 08_results | refresh with RESTORE then REFRESHED; NO_CHANGE; STALE; NAVIGATED |
| 09_results_invalid | result inside a document, reserved outcome, reserved flag, seq 0, seq not increasing |
| 10_scroll_restore | RESTORE valid; outside a document; non-zero x; with INITIAL in one document |
| 11_without_interaction_c2s | a 0.5 CLICK without feature 13: valid with seq and target 0, violations otherwise; INPUT_TEXT without it (fatal) |
| 12_without_interaction_s2c | a non-LINK region and an INTERACTION_RESULT without feature 13 (fatal) |
