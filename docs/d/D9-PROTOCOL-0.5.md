# Protocol 0.5: normative changes for page interaction (draft, merged)

Status: **merged into `docs/PROTOCOL.md`, which defines 0.5 (frozen 2026-12-16, D-194).** This draft is kept as a
historical design reference with its review. Its draft vectors are
`protocol/vectors/` 82 to 96 (01 to 15 here, in order); their decoding was checked against the hand-derived
expectations before the draft directory was removed. Where it differs from PROTOCOL.md, PROTOCOL.md holds. The final
corrections made at the freeze are listed at the end ("Final corrections at the freeze").

- **How it is applied.** Each section below replaces, or adds, the `docs/PROTOCOL.md` section it names. After review,
  the sections are merged into PROTOCOL.md and the draft vectors in `protocol/vectors-0.5/` join `protocol/vectors/`.
  Then the implementation follows. Everything not named here is unchanged from 0.4.
- **Design and rationale:** `docs/d/D9-INTERACTION.md`.
- **Conventions:** those of PROTOCOL.md §0. MUST, MUST NOT, SHOULD and MAY are normative. Every
  `PROTOCOL_VIOLATION` is fatal (§10.6): the peer that finds one reports it and closes the connection.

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
| 13 | INTERACTION | §9.5 regions of every kind; `INPUT_TEXT` (§10.10); `INTERACTION_RESULT` (§10.11); interaction processing (§10.12); the late recapture (§10.13); `BEGIN_DOCUMENT` SAME_PAGE (§9.1); `SCROLL_TO` RESTORE (§10.9). **Requires 8** |

- **INTERACTION requires SCROLL_POSITION (8).** A refresh keeps the user's scroll position through `SCROLL_TO`
  RESTORE, and `SCROLL_TO` exists only with feature 8. A list with 13 and without 8 is a `PROTOCOL_VIOLATION`, in
  `HELLO` and in `HELLO_ACK`, under the existing dependency rule (vector 13).
- Without INTERACTION, a session behaves as in 0.4: LINK regions only, and `CLICK` follows links. The only difference
  is the 0.5 `CLICK` layout (§10.3), which is the same with or without the feature.

## Changes to §7.3 Message table

Two rows are added:

| Opcode | Name | Direction | Section |
|---|---|---|---|
| 0x010D | INPUT_TEXT | C → S, feature 13 | §10.10 |
| 0x0209 | INTERACTION_RESULT | S → C, feature 13 | §10.11 |

- A message of feature 13 in a session without it is a fatal `PROTOCOL_VIOLATION`, as for every feature message
  (§7.1).
- `INTERACTION_RESULT` appears only outside a document. §9.1's list of messages allowed outside a document gains it.

## Change to §9.1 BEGIN_DOCUMENT: flag SAME_PAGE

The `flags` row becomes: "bit 0 WIDTH_CLAMPED, bit 1 TRUNCATED (§9.8), bit 2 SAME_PAGE (feature 13); others 0".

- **Page load.** A page load is the browser document the server shows, from the navigation that created it until the
  next. Such a navigation is a `NAVIGATE`, `BACK`, `FORWARD` or `RELOAD`, a link or form followed, or a navigation
  the page started. Every document of the session shows one page load.
- **SAME_PAGE** says that this document shows the same page load as the previous document of the session. Every
  `target_node` the two documents share names the same element. The server sets it for:
  - the refreshes of §10.12 step 6 and §10.13;
  - a relayout of the same page load after `RESIZE`.
  - A document of a new page load never has it. Neither does a reload.
- **Violations:**
  - SAME_PAGE without INTERACTION;
  - SAME_PAGE on the first document of the session.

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
- A `target_node` value names one element of one page load. Documents with SAME_PAGE keep the value for the same
  element. The server never reuses a value for another element within the session.
- Every region of one element (several line boxes) has the same `target_node`.
- Values have no meaning outside the session: a new connection starts afresh.

**TEXT_INPUT values:**
- **Encoding.** The text follows §3.1 for the session charset:
  - no control character;
  - in a single-byte charset, no byte whose mapping is undefined;
  - in `utf-8`, only well-formed sequences.
  - One exception: with MULTILINE, a line break is the pair CR LF (0x0D 0x0A). A CR or LF outside such a pair, or any
    line break without MULTILINE, is not allowed.
  - The server replaces any other control character of the value (such as a tab) with a space and sets LOSSY.
- **LOSSY:** the value had characters the session charset cannot represent, or control characters. They are
  replaced by `?` (or a space, as above).
- **TRUNCATED:** `text` holds only the beginning of the value, possibly nothing.
  - The server cuts at a character boundary, so that `text` is at most 1024 bytes. In `utf-8` the result may be
    shorter than 1024 bytes.
  - The values of one document total at most 16384 bytes. Beyond that, the server sends empty values with
    TRUNCATED set.
- **PASSWORD:** `text` MUST be empty.
  - A password field's value is never transmitted in any form: not as region text, not as `TEXT` or `SEMANTIC_TEXT`.
  - Its pixels show only the browser's masking characters.

**Violations:**
- a reserved kind, action or flag bit;
- an action that does not match the kind as the table says (except experimental kinds);
- non-empty `text` for BUTTON, CHECKBOX or SELECT;
- non-empty `text` with PASSWORD;
- more than 1024 bytes of `text`;
- LINK `text` that is not ascii;
- TEXT_INPUT `text` that breaks the encoding rules above;
- TEXT_INPUT values of one document totalling more than 16384 bytes;
- with INTERACTION, `target_node` 0;
- without INTERACTION, a kind other than LINK.

**Other rules:**
- Clients MUST accept every defined kind.
- REMOTE_CLICK: a click inside the region is sent as `CLICK` (§10.3).
- TEXT_ENTRY: a click opens the client's text entry (§10.14). It is never sent as `CLICK`.
- When an element is drawn as an image, its regions and its descendants' regions are still sent, above the image in
  paint order (as 0.4).

## Change to §9.8 Document cost

The INTERACTIVE_REGION row becomes: "+ length of `text`". The 32 per object is unchanged. A TEXT_INPUT value
therefore counts against `document_budget` like text, and a document never holds more than 16384 bytes of values.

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
| target_node | `u32` | with INTERACTION: the `target_node` of the region hit; without it, 0 |
| scroll_x, scroll_y | `fx`, `fx` | the client's scroll position of the document when the user clicked, ≥ 0 |

**Violations:**
- a reserved button or flag bit;
- negative scroll;
- with INTERACTION:
  - `seq` that is 0, or not greater than the `seq` of the previous `CLICK` or `INPUT_TEXT` of the session;
  - `target_node` 0. Clicks outside regions are not sent, as in 0.4.
- without INTERACTION, a non-zero `seq` or `target_node`;
- a truncated or over-long payload.

**Without INTERACTION:** the server ignores a click whose revision is not the latest document it sent. Otherwise it
replays the click and, if a navigation results, sends the new document (as 0.4, with the scroll context of §10.12
step 4).

**With INTERACTION:** §10.11 and §10.12.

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
- It follows §3.1 for the session charset:
  - no control character (U+0000–U+001F, U+007F, U+0080–U+009F, or the bytes that map to them);
  - in a single-byte charset, no byte whose mapping is undefined;
  - in `utf-8`, only well-formed sequences.
- One exception: a line break is the pair CR LF (0x0D 0x0A). A CR without LF, or an LF without CR, is not allowed.
- Whether the field accepts line breaks is checked by the server (§10.12 step 4), not by the decoder.

**Violations:**
- `text` over 1024 bytes;
- `text` that breaks the rules above;
- reserved flag bits or a non-zero reserved byte;
- `seq` that is 0, or not greater than the `seq` of the previous `CLICK` or `INPUT_TEXT` of the session;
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
| revision | `u32` | the revision of the latest document completed when the result is sent; 0 if none |

| outcome | Name | Meaning |
|---|---|---|
| 0 | NO_CHANGE | dispatched; the page settled, and nothing visible differs from the document shown |
| 1 | REFRESHED | dispatched; a refresh of the same page was sent (a SAME_PAGE document) |
| 2 | NAVIGATED | dispatched; it led to a navigation: its document was sent, or, for a fragment of the same document, a `SCROLL_TO` FRAGMENT |
| 3 | STALE | not dispatched: the target is not as the client showed it. A document may precede: a refresh, or the page after it navigated by itself (§10.12 step 4) |
| 4 | REFUSED | not dispatched: the target does not accept it (a password field, a disabled or read-only control, a kind that does not match, a point outside the target, a line break for a single-line field, SUBMIT for a multi-line field) |
| 5 | SUPERSEDED | ended by a later `NAVIGATE`, `BACK`, `FORWARD`, `RELOAD` or `STOP` before any document of it was begun; it may have been dispatched |
| 6 | FAILED | dispatched; the page did not settle, or its document could not be made, within the deadline. A non-fatal `ERROR` may precede |

7–0xFF are reserved.

**Session rules (both peers):**
- **One at a time.**
  - A client has at most one interaction outstanding, from sending its `CLICK` or `INPUT_TEXT` until it receives the
    result.
  - A server that receives a `CLICK` or `INPUT_TEXT` before it has sent the result of the previous one has received
    a `PROTOCOL_VIOLATION`. The server can check this: a conforming client sends its next interaction only after the
    result arrived, so it reaches the server after the server sent that result.
  - The server therefore holds at most one interaction, and never stores results waiting to be sent.
- **Exactly once.** Every `CLICK` and `INPUT_TEXT` of a session with INTERACTION receives exactly one
  `INTERACTION_RESULT`, unless the connection ends first.
  - A request that is a violation receives none: the connection ends.
  - When the connection ends, both peers drop the outstanding interaction; nothing is resent on a new connection
    (§10.14).
- **After its documents.** The result is sent after everything the interaction produced: its document's
  `END_DOCUMENT`, a `SCROLL_TO` FRAGMENT, a non-fatal `ERROR`, download offers (§10.8). It never appears inside a
  document.
- **Bounded time.** It is sent within the request deadline the server applies to a load (60 s in the reference
  server).
- **seq.** It restarts with each session. A client starts at any value ≥ 1 and increases it with every interaction.
  A client that has used 0xFFFFFFFF sends no further interaction in that session.

**Violations (checked by the decoder, from the server's stream alone):**
- an `INTERACTION_RESULT` inside a document;
- a reserved outcome or flag bit;
- `seq` 0, or not greater than the `seq` of the previous result of the session;
- `revision` other than that of the latest completed document (0 if none);
- REFRESHED unless a document completed since the previous result (or since the session started), and the latest
  one has SAME_PAGE;
- NAVIGATED without a document completed, or a `SCROLL_TO` FRAGMENT, since the previous result;
- the message without INTERACTION.

**Checked by the client only:** a result whose `seq` is not that of its outstanding interaction, or a result while
none is outstanding, is a `PROTOCOL_VIOLATION`.

## New §10.12 Interaction processing (server, normative)

The server handles requests one at a time, in the order received. With INTERACTION, a `CLICK` or `INPUT_TEXT` is
processed as follows.

**1. Admission.**
- A `CLICK` or `INPUT_TEXT` waits for the requests received before it. It never abandons them. A load in progress
  ends first, and the interaction then finds a newer document (step 2).
- The late recapture (§10.13) is cancelled if it has not begun its document. A begun document is completed first, as
  every document is (§10.7).

**2. Revision.**
- A `CLICK` MUST name the latest completed document. Otherwise the answer is STALE, with no refresh: a newer document
  was already sent.
- An `INPUT_TEXT` MAY name an older document of the same page load: one followed only by SAME_PAGE documents. A text
  entry thus stays usable across a refresh. The target is then checked against the latest document instead: it must
  have a TEXT_INPUT region with that `target_node`.
  - Otherwise the answer is STALE, with no refresh.
  - A revision of another page load is always STALE, with no refresh.

**3. Target, against the document.**
- `target_node` MUST name a region of that document, of a kind the message suits:
  - `CLICK`: LINK, BUTTON or CHECKBOX;
  - `INPUT_TEXT`: TEXT_INPUT, without PASSWORD.
- For a `CLICK`, the point MUST lie inside one of that element's regions, in the layer given.
- Otherwise the answer is REFUSED.

**4. Target, against the live page, then the actual hit target**, in this order, with no other work in between, and
immediately before the dispatch:
1. The browser still shows the page load of the latest document. If the page navigated by itself since, the server
   sends a document of the page as it is now (a new page load: no SAME_PAGE), and the answer is STALE.
2. The element still exists, is connected, is rendered (it has a box, and is not `visibility: hidden`), and has the
   same kind. A checkbox is still a checkbox.
3. The element is not disabled. For `INPUT_TEXT` it is not read-only, and it is **not a password field at this
   moment**, whatever its region said. Otherwise the answer is REFUSED.
4. *`CLICK` only:*
   1. The browser is scrolled to the client's `scroll_x`, `scroll_y`, and the scroll actually reached is read back.
      If it differs by more than 1 px on either axis, the answer is STALE.
   2. The viewport point is computed from the layer, the point and the scroll actually reached. It must lie inside
      the viewport.
   3. **Hit test.** The browser's own hit test at that viewport point (the topmost element that receives pointer
      events) MUST be the target element or a descendant of it, in the composed tree. A target that has merely
      the point inside its box, but is covered by another element, fails.
5. *`INPUT_TEXT` only:*
   - with a line break, the element MUST be multi-line;
   - with SUBMIT, it MUST be single-line.
   - Otherwise the answer is REFUSED.
- Any other failure in this step is STALE. The server first sends a refresh of the page as it is (step 6), so that
  the client sees it.

**5. Dispatch.**
- `CLICK`: a primary button press and release at the viewport point.
- `INPUT_TEXT`:
  - focus the element, replace its whole value with `text`, firing the input events a user's typing fires;
  - with SUBMIT, an Enter key press and release.

**6. Completion.**
- **Navigation.** If the dispatch starts a navigation, the answer is a document of the new page load (no SAME_PAGE;
  its usual history entry; INITIAL or top), then NAVIGATED.
  - A navigation to a fragment of the same document sends `SCROLL_TO` FRAGMENT (§10.9) instead, then NAVIGATED.
- **Otherwise, the page settles:** no layout or DOM change for 500 ms, at most 5 s. A page that has not settled
  after 5 s is captured as it is.
- **Refresh.** The page is then captured again and compared with the document shown. If anything visible differs,
  the server sends a **refresh**, then REFRESHED. A refresh is:
  - a full document of the same page load, with a new revision and SAME_PAGE;
  - the same `target_node` values for the same elements;
  - a `SCROLL_TO` RESTORE inside it;
  - no new history entry, unless the page itself added one (`history.pushState`), which `BEGIN_DOCUMENT.url` then
    shows.
- **No change.** If nothing visible differs, nothing is sent, then NO_CHANGE.
- A navigation the page starts after the result has been sent is not followed by a document until the next request.
  The next interaction then finds it (step 4.1).
- **Bounds.** At most one document is sent per interaction. The server never refreshes continuously.

**7. Superseding.**
- A `NAVIGATE`, `BACK`, `FORWARD`, `RELOAD` or `STOP` received while an interaction has no result yet ends it:
  - If no document of the interaction has begun, the answer is SUPERSEDED. It is sent before anything the later
    request produces.
  - If its document has begun, the document is completed (§10.7), its result is sent as usual, and the later
    request is processed after it.
- `RESIZE` does not supersede an interaction: it waits its turn.
- **Disconnect.** When the connection closes, the interaction is abandoned at whatever step it is. Nothing is sent,
  and nothing carries over to a new connection.

**8. Logging.** Neither peer records the `text` of an `INPUT_TEXT`, or a TEXT_INPUT value, in any log, trace or
diagnostic. Its length, `seq`, `target_node` and outcome may be recorded.

## Change to §10.9 SCROLL_TO: reason 2 RESTORE

The reason row becomes "0 INITIAL, 1 FRAGMENT, 2 RESTORE (feature 13); others reserved".

**RESTORE:**
- appears only inside a document with SAME_PAGE, with `revision` equal to that document's;
- `x` = `y` = 0, `flags` 0 and `url` empty;
- at most one `SCROLL_TO` of any reason per document. INITIAL and RESTORE exclude each other;
- the client applies it at `END_DOCUMENT`: it keeps the scroll position it had, clamped to the new document as
  §10.9 says, instead of going to the top. A client that renders progressively MAY apply it earlier.

The servers send RESTORE only in refreshes (§10.12, §10.13).

**Violations, in addition to §10.9:**
- RESTORE without INTERACTION;
- RESTORE outside a document, or in a document without SAME_PAGE;
- RESTORE with a non-zero `x` or `y`;
- RESTORE with flags or a `url`;
- a second `SCROLL_TO` in one document.

## New §10.13 Late recapture (feature 13)

After a document of a new page load, the server MAY check the page **once**, at most 5 s after that document's
`END_DOCUMENT`. It then sends one refresh (§10.12 step 6: SAME_PAGE, RESTORE) if all of these hold:
- the page changed visibly, for example images that loaded since, or text added;
- no request has been received since the document;
- the session is otherwise idle.

Then:
- **No result message.** It is not an interaction: no `INTERACTION_RESULT` is sent for it.
- **At most one** per page load. Never after a refresh, and never repeated.
- **Cancelled** by any request the client sends. If its document has already begun, it is completed first (§10.7).

## New §10.14 Client behaviour for interaction (normative where marked)

**Text entry.**
- The client opens a modal text entry for a TEXT_ENTRY region, showing:
  - the region's `text`;
  - when the session uses the plaintext transport (§6.1), a visible notice, every time the entry opens, that the
    text is sent **unencrypted** to the Splitweb server (MUST);
  - when TRUNCATED or LOSSY, a notice that sending replaces the whole value, including what could not be shown
    (MUST).
- **Password fields.** For PASSWORD, the client MUST NOT open the entry, and MUST NOT send `INPUT_TEXT`. It says that
  password fields are not supported.
- **Encoding.** The client sends only text that is valid for `INPUT_TEXT` in the session charset, at most 1024
  bytes. Characters it cannot convert are not replaced silently: it tells the user, and sends nothing until the text
  can be converted. Single-line entries accept no line break.
- **Own copy.** The entry keeps its own copy of the value and of the region's `revision`, `target_node` and flags. It
  never refers to the document's storage, which a new document replaces.
- **Invalidation (MUST).** The client closes an open entry without sending anything, and tells the user that the
  text was not sent, when:
  - a document without SAME_PAGE begins: another page load;
  - a SAME_PAGE document completes in which that `target_node` has no TEXT_INPUT region, or has one with PASSWORD;
  - the connection closes.
  - A SAME_PAGE document in which the region still exists, without PASSWORD, does not close the entry.
- **Sending.** When the user confirms, the client sends `INPUT_TEXT` with the revision the entry was opened on. If an
  interaction is outstanding, it waits for that result first; if a document of another page load arrives
  meanwhile, the entry is invalidated as above, and nothing is sent.
- **No resend.** A client MUST NOT send again, on its own, a `CLICK` or `INPUT_TEXT` that was outstanding when the
  connection closed. The page may already have acted on it, such as a form submitted.

**Outstanding interaction.**
- The client shows that an interaction is outstanding (its status text), and does not send another one until the
  result arrives.
- `NAVIGATE`, `BACK`, `FORWARD`, `RELOAD` and `STOP` remain available. `STOP` ends a pending interaction with
  SUPERSEDED (§10.12 step 7).

**Logging.** The client records no entered text and no TEXT_INPUT value (§10.12 step 8).

**Memory accounting.**
- A region keeps its `flags` and `target_node`: 6 more bytes per region in the reference client. Its `text` is in
  the document cost (§9.8), so `document_budget` bounds it as before.
- The interaction state is bounded independently of any document:
  - one outstanding interaction (`seq`, kind, revision);
  - one text entry: its copy of the value (1024 bytes), the edited text (1024 bytes), the conversion buffer, and the
    dialog's own resources;
  - at most one `INPUT_TEXT` waiting to be sent (16 + 1024 bytes).
  - The client counts this fixed amount in the overhead it subtracts before choosing `document_budget`.
- Without INTERACTION, none of this exists.

## Conformance and the draft vectors

There are three distinct levels of checking. Passing one says nothing about the next.

1. **Assembly validity.**
   - `protocol/tools/vecasm.py --check` confirms that each `.bin` is exactly the assembly of its `.vec`: frame
     lengths, opcodes and field encodings as written.
   - It knows no message meanings. A vector that contradicts this specification still passes.
2. **Decoder conformance.**
   - These are the rules a decoder can check from one direction of one session, listed under "Violations" above. The
     draft vectors and `protocol/vectors-0.5/EXPECTED.md` cover them.
   - The expectations are derived by hand from this draft. Nothing has checked them yet: no 0.5 decoder exists.
   - On merge, the reference decoder (`refclient/decode.py`) implements 0.5. Its generated `.txt` files are then
     reviewed against this specification, never adjusted to the code, as for every vector.
3. **Session conformance.**
   - These are the rules that need both directions, or the browser's state, and that no single-direction vector can
     show:
     - one interaction at a time;
     - each result answers the outstanding `seq`;
     - exactly once;
     - ordering after documents;
     - superseding;
     - staleness and the hit test;
     - text-entry invalidation and no resend;
     - no password values or entered text in logs.
   - They are tested at implementation by host tests of the server and the client (`docs/d/D9-INTERACTION.md` §7).

As for every vector, a stream may contain several faults so that one vector covers several rules. The decoder reports
each one and continues, ignoring the faulty frame for the checks of later frames: it does not raise the last `seq`,
and it counts as neither a result nor a document. A real peer stops at the first fault, since every violation is
fatal.

| Vector | Checks |
|---|---|
| 01_version_0.4_refused | a 0.5 server refuses a 0.4 client, reason naming both versions |
| 02_regions_interaction | every region kind with flags, ids and values; TRUNCATED with a short value; PASSWORD with empty text |
| 03_regions_invalid | PASSWORD with text, BUTTON with text, value over 1024 bytes, reserved flag, kind/action mismatch, target 0, CR LF without MULTILINE, lone LF, control byte, undefined byte, LINK not ascii |
| 04_click | 0.5 CLICKs in the document and in a layer, with scroll and increasing seq |
| 05_click_invalid | seq not increasing, seq 0, reserved flag, reserved button, negative scroll, target 0, short payload |
| 06_input_text | single-line, SUBMIT, multi-line with CR LF, empty value, an older revision, windows-1252 high characters |
| 07_input_text_invalid | 1025 bytes, control byte, lone LF, lone CR, DEL, undefined byte 0x81, reserved bits, target 0, seq not increasing |
| 08_results | load; refresh (SAME_PAGE, RESTORE) then REFRESHED; NO_CHANGE; STALE without and after a refresh; REFUSED; NAVIGATED by fragment and by document; SUPERSEDED; FAILED after an ERROR |
| 09_results_invalid | result inside a document, reserved outcome 7, reserved flag, seq 0, seq not increasing, revision not the latest, REFRESHED without a document, REFRESHED after a document without SAME_PAGE, NAVIGATED without a document or fragment |
| 10_scroll_restore | RESTORE valid; outside a document; in a document without SAME_PAGE; with a position; with a url; beside INITIAL; SAME_PAGE on the first document |
| 11_without_interaction_c2s | a 0.5 CLICK without feature 13: valid with seq and target 0, violations otherwise; INPUT_TEXT without it (fatal) |
| 12_without_interaction_s2c | a non-LINK region, SAME_PAGE and RESTORE without feature 13; INTERACTION_RESULT without it (fatal) |
| 13_feature_requires_scroll | `HELLO` listing INTERACTION without SCROLL_POSITION |
| 14_input_text_utf8 | `utf-8` session: two- and three-byte characters with CR LF valid; ill-formed, overlong, surrogate, truncated sequence and C1 control U+0085 not |
| 15_region_values_total | sixteen values of 1024 bytes (16384, valid), then one byte more in the same document |

## Review before freezing (D-193)

The operator asked for a review of the draft and the vectors on six points before the protocol is frozen. Each
finding and its correction follows.

1. **Bounded pending interactions and BUSY results.**
   - Finding: a BUSY result had to wait behind the outstanding result. A faulty client could make the server store
     any number of them.
   - Correction:
     - BUSY is removed.
     - A second interaction before the previous result is a violation the server can check.
     - An interaction waits behind a load instead of being refused, and then finds the newer document (STALE).
     - The server holds at most one interaction and no queued results.
2. **Sequence validation, ordering, exactly once.**
   - Findings:
     - The "previous valid message" wording assumed that peers continue after a violation; every violation is fatal.
     - The result's `revision` was loosely defined.
     - Fragment navigations had no completion.
   - Correction:
     - `seq` simply increases.
     - The result carries the latest completed revision, which the decoder checks.
     - REFRESHED and NAVIGATED require their document (or fragment) since the previous result.
     - Exactly-once is stated per session, with the disconnect case.
3. **Navigation, refresh, disconnect, stale targets.**
   - Findings:
     - Superseding covered only steps 5 and 6.
     - A refresh already begun could not be withdrawn (§10.7).
     - A page that navigated by itself had no rule.
     - Nothing forbade resending after a reconnect.
   - Correction:
     - Superseding applies at any step before a document of the interaction begins; a begun document completes and
       reports normally.
     - A self-navigated page yields a new-page document and STALE.
     - Disconnect abandons the interaction, and resending is forbidden.
     - The live element must also be rendered.
4. **Open text entry.**
   - Finding: the client could not tell a refresh from a new page load, so it could not know when its entry became
     meaningless.
   - Correction:
     - `BEGIN_DOCUMENT` gains SAME_PAGE.
     - The entry is invalidated by another page load, by its region's disappearance or change to PASSWORD, and by a
       disconnect.
     - It keeps its own copy of the value.
5. **Input encoding, truncation, password confidentiality.**
   - Findings:
     - The text rules ignored `utf-8`, C1 controls and undefined bytes.
     - TRUNCATED was defined as "the first 1024 bytes", which a character boundary or the per-document limit
       contradicts (vector 02 sent TRUNCATED with 16 bytes).
     - The password rule covered region text only.
   - Correction:
     - Both directions follow §3.1, with CR LF as the only exception.
     - TRUNCATED means "a prefix, possibly empty", cut at a character boundary.
     - Password values are excluded from every message.
     - The plaintext notice is shown at every opening.
6. **Client memory and the feature disabled.**
   - Findings:
     - Refreshes need `SCROLL_TO`, but INTERACTION did not require SCROLL_POSITION.
     - Interaction state was not accounted.
   - Correction:
     - INTERACTION requires 8.
     - SAME_PAGE and RESTORE are violations without 13.
     - The client's interaction state is a fixed amount outside `document_budget`, and absent without the feature.

## Final corrections at the freeze (D-194)

The operator accepted the draft and its expectations subject to five corrections, applied in `docs/PROTOCOL.md`:

1. **Deadlines** (§10.12 "Deadlines"). An interaction's time runs from its receipt; waiting behind earlier requests
   counts. The dispatch never begins later than 10 s after receipt (otherwise STALE, nothing dispatched), and the
   result is sent within 60 s of receipt, except that a begun document is completed first.
2. **Revalidation of text targets** (§10.12 step 5). After the focus, the element is checked again (still eligible,
   unchanged value, now the focused element) before anything is entered. Before Enter, it is checked again; if it no
   longer qualifies, Enter is not sent and the result carries the new flag NOT_SUBMITTED (§10.11; vectors 08, 09).
3. **No silent overwrite** (§10.12 steps 2 and 4, §10.14). An older revision is accepted only if the field's value
   and flags did not change since it; the live value must equal the captured one. A client whose open entry sees
   the field change shows the new value and requires a new confirmation.
4. **URLs in logs** (§10.12 step 8). A GET form puts entered values in the next URL's query, so no log records the
   query or fragment of any URL.
5. **Late recapture** (§10.13). Origin at `END_DOCUMENT`; the check begins within 5 s; nothing is sent after 10 s;
   cancellation by any request listed there before its `BEGIN_DOCUMENT`, with no retry; a begun refresh completes
   first.
