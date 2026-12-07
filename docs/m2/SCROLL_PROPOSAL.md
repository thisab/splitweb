# Proposal: scroll position and same-document fragments (protocol 1.2)

Status: **superseded by `PROTOCOL_1_2.md`** (the protocol 1.2 specification candidate,
D-106), which is the text under review. Kept as the record of the proposal. Nothing here
is implemented, and `PROTOCOL.md` is unchanged. After approval the text moves into `PROTOCOL.md`, with test vectors in
`protocol/vectors/`, before any code (AGENTS.md).

## 1. Problem

- Every document is shown from its top: `BEGIN_DOCUMENT` has no scroll position, and
  the client resets scrolling on each new revision.
- A link to `#section` therefore cannot bring its target into view.
- A link to another fragment of the document already shown makes the server send the
  whole document again (D-094), only to change the address bar.

What must not change: the client scrolls locally and never reports its scroll position
continuously (AGENTS.md, out of scope).

## 2. Proposed addition

A new minor version, **1.2**, adds one feature and one server-to-client message.

**Feature 8, `SCROLL_POSITION` (1.2).** When it is enabled, the server may send
`SCROLL_TO`. A client lists it in `HELLO` only after it has received a server preamble
with minor version 2 or higher, as §5.9 already requires for 1.1 features.

**`SCROLL_TO` (`0x0208`, S → C, feature 8):**

| Field | Type | Meaning |
|---|---|---|
| revision | `u32` | the document this applies to |
| x | `fx` | wanted horizontal scroll position, in document coordinates (≥ 0) |
| y | `fx` | wanted vertical scroll position, in document coordinates (≥ 0) |
| reason | `u8` | 0 INITIAL, 1 FRAGMENT, 2 RESTORE (reserved for §6), others reserved |
| flags | `u8` | bit 0 URL_ONLY: change the shown URL, keep the scroll position; others 0 |
| url | `bstr16` (ascii) | the new shown URL; empty means unchanged |

## 3. Rules

**Placement and ordering**
- **Inside a document**, between `BEGIN_DOCUMENT` and `END_DOCUMENT` and with `revision`
  equal to that document's: it gives the document's initial position, which the client
  applies at `END_DOCUMENT` instead of the top. A client that renders progressively MAY
  apply it earlier. At most one per document; a second one is a `PROTOCOL_VIOLATION`.
- **Outside a document**, with `revision` equal to the last completed document: a
  same-document navigation (reason FRAGMENT). The client scrolls without changing the
  document, and shows `url` if it is not empty.
- **Any other revision**, older or not yet seen, is ignored without error. This is
  possible because frames still in transit are never discarded (§10.7).

**Document identity**
- `SCROLL_TO` never creates a revision. The shown document keeps its revision, objects
  and regions, so a `CLICK` sent before or after it stays valid.
- The server records a new history entry for a fragment exactly as it does today
  (D-094).

**Clamping**
- The client clamps `y` to `[0, max(0, height − viewport height)]` and `x` likewise,
  using the dimensions of the document as received.
- Clamping is not an error: the server computes positions for the viewport it last
  received, and a RESIZE may be in transit.
- With `WIDTH_CLAMPED`, `x` is 0 in practice.

**Missing targets**
- When the fragment names no element, Chromium does not scroll. The server mirrors
  this:
  - for a new document, it sends no `SCROLL_TO` (the top);
  - for the same document, it sends `SCROLL_TO` with URL_ONLY (the address changes, the
    view does not).
- The server takes the target position from Chromium after the fragment navigation in
  its own tab (`scrollY` with the client's viewport size). This accounts for
  `scroll-padding`, `scroll-margin` and fixed headers as Chromium does.

**Interaction with other messages**
- `RESIZE` produces a new document, which starts at its top unless that document
  carries a `SCROLL_TO`.
- `STOP` does not withdraw a `SCROLL_TO` already sent.

## 4. Negotiation and compatibility

- **1.0 and 1.1 sessions, or 1.2 without feature 8:** today's behaviour. Each document
  opens at its top, and a same-document fragment resends the document (D-094). Nothing
  changes for existing clients.
- **New fields:** none in existing messages. `BEGIN_DOCUMENT`'s layout is frozen
  (§6.2), which is why the position travels in a separate message.
- **Decoder limits:**
  - fixed length 14 bytes plus `url`, with `url` encoded as `BEGIN_DOCUMENT.url` and
    at most 1024 bytes (as `DOWNLOAD_OFFER.url`);
  - no allocation beyond the URL;
  - `reason` and `flags` values outside the table are a `PROTOCOL_VIOLATION`.

## 5. Vectors to add before code

1. `SCROLL_TO` inside a document: decoded, then applied at `END_DOCUMENT`.
2. A position beyond the document height: clamped.
3. A same-document `SCROLL_TO` with a new URL.
4. URL_ONLY.
5. A stale revision: ignored.
6. Two `SCROLL_TO` in one document: violation.
7. `SCROLL_TO` in a session without feature 8: violation.
8. Truncated message; oversized `url`; reserved `reason`.
9. Negotiation: a 1.1 server never enables feature 8; a 1.2 client talking to a 1.1
   server does not list it.

## 6. Future: Back and Forward to the previous scroll position (not proposed now)

The server cannot restore a position it never learns, so restoration needs one report
per navigation, not continuous reporting. One possible design, for later:
- a client-to-server `VIEW_POSITION` (`u32 revision`, `fx x`, `fx y`), sent once,
  immediately before a `BACK`, `FORWARD`, `NAVIGATE`, `CLICK` or `RESIZE`;
- the server stores it with the history entry it is leaving;
- on return, it answers with `SCROLL_TO` reason RESTORE.

Layouts differ between visits (live sites, another viewport size), so a robust restore
would anchor the position to the element at the top of the viewport rather than to a
raw `y`. The same report would let a `RESIZE` keep the reader's place, the most visible
annoyance after resizing today. Reason value 2 is reserved for this.

## 7. Alternatives considered

| Alternative | Why not |
|---|---|
| A scroll field in `BEGIN_DOCUMENT` | changes a frozen layout; a major version |
| Fragment anchors as named regions, scrolled by the client | the client would resolve fragment names, and targets inside layers or under fixed headers need Chromium's rules |
| Resending the document with a position | works for new documents, but keeps the cost of resending for same-document fragments |
| Continuous scroll reporting | excluded by the project's scope |
