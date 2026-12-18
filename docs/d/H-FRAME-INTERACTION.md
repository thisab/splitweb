# H phase 2: clicks inside frames (design)

Status: **revision 2, approved by the operator and implemented (D-214) on branch `frames`.**
- It follows D-212 (phase 1: frame content as bitmaps, never clickable) and the first independent review of
  2026-12-18, which asked for frame identity and an in-frame hit test rather than a check of the outer frame's
  geometry.
- Revision 2 takes in the second independent review (Opus, 2026-12-18). Its findings and what changed are in §11.
- Text entry inside frames is not part of this phase (§8).
- The operator prefers protocol 0.5 wire compatibility. Protocol 0.6 is deferred.

## 1. Scope and boundaries

In scope: a click from the user on a link, button or checkbox drawn inside a frame that D-212 shows. The server
validates the actual element under the point at every level of the frame chain. It also validates that what the
frame shows has not changed since the document was sent. It dispatches the click only if every check passes, and
otherwise answers STALE or REFUSED, as for the main document.

Unchanged boundaries:
- the 0.5 wire format and the released 0.5-A client;
- identity stays honest (D-007), and nothing solves or automates a challenge;
- the sandbox and the network guard (D-092) are unchanged;
- one tab per session; scripts run only in isolated worlds (D-192);
- no logic for particular sites.

Out of scope here:
- text entry in frames;
- `<object>`/`<embed>`;
- frames that D-212 does not show (placeholder, omitted, hidden, clipped);
- frames under a geometric or visual effect (§4.3).

## 2. Wire format: no change; protocol text: an optional server extension

A click inside a frame fits the 0.5 messages as they are:
- regions of the existing kinds LINK, BUTTON and CHECKBOX;
- `target_node` is opaque to the client, and the server chooses it per element (§9.5). An element inside a frame
  gets a value like any other. A new frame load within the same main page load gives new values. §9.5 allows
  that ("never reuses a value for another element");
- `CLICK` already carries the target, the layer, the point and the scroll;
- the results OK, STALE and REFUSED keep their meaning.

The normative text does change, because today it excludes frame targets:
- §9.5 "its descendants' regions are still sent, above the image" means DOM descendants, and a frame's document
  is not one of them;
- §10.12 step 4.4.3 requires the hit test to find the target or one of its descendants. A click inside a frame
  is therefore STALE under the current text.

Proposal: a **server extension worded as a MAY** in §9.5 and §10.12. A server MAY send regions for elements
of the frames it shows, and if it does, it MUST validate them by the frame chain (§5). Released 0.5 servers, which
send none, stay conformant, and a 0.5 client is unaffected. No version change, no vector change. This needs the
operator's agreement, and a decision that supersedes D-212 point 4 and the frame exclusions of D-191 and D-193.
The protocol-first rule applies: the PROTOCOL.md text comes before the code.

Deferred, protocol 0.6: an IN_FRAME region flag plus the frame's host, so that a client can show "inside a frame
from example.org" before the click. It informs the user. It is not needed for safety.

## 3. Frame identity

A target inside a frame is held by the server as a chain, never sent:

    main load:  (main frameId, main loaderId)
    level i:    (owner backendNodeId in the parent document, child frameId, child loaderId, session)
    element:    backendNodeId in the innermost document

- `session` is the CDP session (target) of the document. backendNodeIds of an out-of-process frame (OOPIF) belong
  to its own target, and may repeat values of the main target.
- **Allocation key.** `target_node` values are allocated by the key (session, frameId, loaderId, backendNodeId),
  not by backendNodeId alone. Today `Targets` (`server/browsing/convert.py`, `Targets.map`) is keyed by
  backendNodeId alone and is reset only when the main load key changes. With OOPIFs that would let an id collide
  with a main-document id and name the wrong element.
- The child frameId is the frame the owner element shows. It is checked with `DOM.getFrameOwner(frameId)` in the
  parent's session (confirmed in `browser_protocol.json`: returns `backendNodeId`).
- A `target_node` maps to exactly one chain for the lifetime of the session (§9.5).
- Depth is capped at 3 levels below the main document. Deeper elements get no region.

## 4. Regions inside frames (conversion)

### 4.1 Sources
- **Same-process frames.** They are already in the DOM snapshot (`contentDocumentIndex`). Their layout bounds are
  in the child document's own coordinates. Verified 2026-12-18 with the D-212 fixtures: a child's first box is at
  0,0, not at the iframe's position.
- **Out-of-process frames** (cross-site under the headed backend). They are absent from the main snapshot. With
  `Target.setAutoAttach {autoAttach, waitForDebuggerOnStart: false, flatten: true}`, each OOPIF gets its own
  session. There, `DOMSnapshot.captureSnapshot` and `Page.createIsolatedWorld` run as on the main page.
  - Auto-attach is set again in every child session, so that nested OOPIFs attach too.
  - Workers are not wanted. The `filter` parameter (`TargetFilter`) can restrict attachment to iframes, but it is
    experimental in `browser_protocol.json`. Without it, other target types that attach are detached at once and
    not used.
  - Sessions are attached only with `--frames show` and INTERACTION, and detached at every new main page load.

### 4.2 Which frames
- Only frames whose D-212 state is "shown": the user sees their pixels. Placeholders, omitted frames (the future
  filter of ROADMAP section I), hidden and clipped frames get no regions, at any depth.
- **Coherence with the bitmap.** The frame's visible-state digest (§5.3) is computed before the snapshot and again
  after the frame's pixels are taken. If the two differ, the frame gets no regions, so that the regions match the
  picture sent.

### 4.3 Geometry and visual effects
- A child box is mapped to page coordinates as: owner content box (border box minus `clientLeft`/`clientTop` and
  padding), plus the box in the child, minus the child document's scroll offset.
- The result is clipped to the owner's content box and to every clip of the owner's ancestors, as main-document
  regions are clipped.
- **No regions inside a frame** when, at any level, the owner or any of its ancestors has:
  - `transform`, `scale`, `rotate`, `translate` other than none or a pure translation;
  - `zoom` other than 1, `perspective`, or `offset-path`;
  - opacity below 1, a `filter`, `backdrop-filter`, `mask`, `clip-path` or a `mix-blend-mode` other than normal.
- A general check backs these up: the owner's content-box size in parent coordinates equals the child's
  `innerWidth` and `innerHeight` within 1 px. It catches zoom and scaling, though not rotation.
- The bitmap is still shown in all these cases. This is what makes a transparent or disguised frame unclickable
  (§5.7).

### 4.4 Kinds, order and caps
- LINK, BUTTON and CHECKBOX, by the D-195 rules applied in the child document.
- No TEXT_INPUT (§8). Text fields inside frames, password fields included, get no region, so nothing can be
  entered in them, and a click on them is REFUSED at step 3. A `cursor: pointer` wrapper region can still focus a
  password field inside it through the descendant rule, as in the main document.
- **Emission order.** A frame's regions are emitted at the owner's `paint_order` position, as §9 requires
  (non-decreasing `paint_order`). Within a layer the client takes the last region sent that covers the pixel
  (`libsplitweb/src/sw_render.c`, region pick). Frame regions sent after all main-document regions would sit above
  main-page overlays painted over the frame.
- **Caps.** Frame regions count in the 512-per-document cap with lower priority than main-document regions (a
  priority for the cap, not an emission order), with at most 128 per frame.

## 5. Click validation (the stale-target protection)

This extends §10.12 step 4 for a target inside a frame. Any failure is STALE, preceded by a refresh, unless it says
otherwise. The order matters: all state checks first, then the hit tests, then the dispatch.

1. **Main page load**, as now (step 4.1).
2. **Image delivered.** If the client refused the frame's image, or reported it DECODE_FAILED (CLIENT_ERROR), the
   click is REFUSED. The user then saw a placeholder, not the frame.
3. **Frame chain and visible state**, for every level:
   - The owner element exists, is connected and rendered, still shows the same child frameId, and meets §4.3 (no
     transform, zoom or visual effect at any ancestor).
   - The child's loaderId is unchanged. A frame that navigated by itself is STALE with a refresh, which then shows
     the frame's new content.
   - The owner's content box is within 1 px of the box used for the document's regions.
   - **The frame's visible-state digest equals the one computed at capture.** It is one isolated-world script per
     frame document, bounded by a node and byte cap; a frame over the cap gets no regions. It covers:
     - text nodes and their client rects inside the frame's viewport;
     - the region set: kind, bounds, checked, disabled, href;
     - each image's `currentSrc` and rect;
     - the document's scroll offset and nested scroll offsets;
     - the element count.

     This catches changes inside a frame whose outer box did not move: the same node with a new label ("Accept"
     becoming "Reject all"), another element swapped in under the point, content moved by an inner scroller, a
     same-document change. A mismatch is STALE with a refresh, so the user sees the new picture first.
4. **Element**, in the innermost document's isolated world: connected, rendered, same kind, not disabled (steps
   4.2 and 4.3 as now; disabled is REFUSED).
5. **Scroll.**
   - The main scroll is restored and read back as now (step 4.4.1).
   - The frame's own scroll is never changed by the server. It is covered by the digest.
   - After the D-200 scroll wait, items 1 to 4 run again in full. The settle wait watches only the main document
     today (`SCROLL_SETTLE_JS`), and a frame may react to the scroll.
6. **Hit tests, innermost level first, the main level last**, at the viewport point mapped into each level:
   - in a child, `elementFromPoint` MUST be the target or a descendant of it in the composed tree (last level), or
     the next owner (other levels). Any other frame host at the point, `<object>`/`<embed>` included, fails;
   - in the main document, `elementFromPoint` MUST be the level-1 owner itself, and the point must lie in its
     content box (not its border or padding).

   The main level comes last because an overlay placed over the frame is the most likely change. The 10 s
   interaction expiry is checked again after the last level.
7. **Dispatch.** `Input.dispatchMouseEvent` press and release at the main viewport point on the page session, with
   nothing awaited between the main-level hit test and the dispatch. Chromium routes the event to the frame,
   including an OOPIF: this was observed in the investigation.

### Remaining race
- For a frame chain the window between the checks and the dispatch is N+1 round trips, not one.
- For an OOPIF, the browser routes the input by compositor hit-testing data, asynchronously.
- The ordering of item 6 keeps the window smallest where a change is likeliest.
- To verify while implementing: for same-origin levels, one script call through `contentDocument` would avoid a
  round trip. It depends on whether the isolated world maps across the frames.
- Optional, for detection only: a one-shot capture-phase listener in the target document's isolated world logs a
  trusted click that lands outside the target.
- The race is documented, not removed. A change seen afterwards is reported by the comparison of step 6 (refresh).

### What the digest does not see
- Changes of pixels only: canvas, video, a CSS colour or background, generated `::before` content. A frame crop is
  keyed by its pixels (`bitmaps.py`, `pixel_key`), so such a change shows up as a refresh at the next comparison,
  not before a click.
- Frames whose text changes all the time (tickers, countdowns, carousels) end STALE on every click: in effect they
  are not clickable. The reason is logged ("frame content changed") and documented.
- A clipped-screenshot comparison before each click was considered and rejected (§11): carets, animations, video
  and focus rings would make most widget and advertising frames STALE on every click. Frames partly off-screen
  would need a capture beyond the viewport that the page can observe. And every click would pay for a screenshot.

## 6. Completion and history
- A click in a frame that navigates the main frame (`target=_top`, a form posted to `_top`) is a navigation, as now.
- `window.open` and `target=_blank`: as now (D-195 point 5).
- A navigation of the frame itself: the page settles, and the capture and the comparison report a refresh
  (SAME_PAGE). The frame's elements get new `target_node` values.
- **Frame navigations and session history.** A frame navigation adds a session-history entry while the main
  loaderId stays the same. A later BACK or FORWARD may then move only the frame. §9.1 treats BACK as a navigation,
  whose document is a new page load without SAME_PAGE. D-195 sets SAME_PAGE whenever the load key is equal. The
  protocol text must say which applies, and a test must cover it. This already concerns frames that navigate by
  themselves with `--frames show`.
- Child sessions that detach (frame removed, process gone) drop their chains. A click on them is STALE.

## 7. Costs and budgets
- No new bitmap work: frame pixels are those of D-212.
- One snapshot and one digest per shown frame per capture. They are bounded by the D-212 frame cap (16), the depth
  cap, and an **aggregate per-capture cap** on snapshot bytes and time for all frames together (a per-frame cap
  alone would allow 16 times the main one). Frames past the aggregate cap get no regions.
- Memory: one session per OOPIF. Under the headed backend, OOPIF processes exist already. Attaching adds no
  process.
- The future filter (ROADMAP section I) acts before all of this: an omitted frame gets no session use, no
  snapshot and no regions.

## 8. Text entry inside frames (deferred)
Not in this phase. It would need focus and value checks across sessions (§10.12 step 5; `DOM.focus` does not
reach OOPIFs, as the investigation showed) and a password guard per frame. It will be proposed separately after
clicks are validated.

## 9. Tests (local fixtures, both backends)
- **OK:** a link and a button in a same-origin frame, a cross-site frame (OOPIF under headed), a nested frame and
  `srcdoc`, each with the page's handler shown to have run inside the frame.
- **STALE, outer changes:**
  - an element covering the frame at the point;
  - a frame moved or resized after the document;
  - a frame that navigated by itself;
  - an owner given a transform, zoom or opacity after the document.
- **STALE, changes inside a frame whose box did not move:**
  - the same button relabelled;
  - another element swapped in under the point;
  - the frame scrolled by itself;
  - an inner scroller moved;
  - an element removed;
  - a same-document change.
- **REFUSED:** a disabled button in a frame; a frame whose image the client refused.
- **No regions:**
  - frames hidden, opacity 0, opacity 0.01, opacity on an ancestor;
  - filter, mask, clip-path, blend modes;
  - frames clipped, placeholders, over the cap, deeper than 3;
  - frames whose digest changed between snapshot and pixels.
- **Decoy:** a decoy above a frame with `pointer-events: none`. Its frame is still clickable only if no visual
  effect applies. The behaviour is documented.
- **Order and caps:** regions in `paint_order` with a main-page overlay above a frame; the 512, 128 and
  aggregate caps.
- **History:** BACK after a frame navigation, with its SAME_PAGE outcome as the text defines it.
- **0.5 unchanged:** conformance and vector checks; the synthetic 0.5 client clicks frame regions without change.

## 10. Order of work, after approval
1. A decision recording this design, superseding D-212 point 4 and the frame exclusions of D-191 and D-193.
2. PROTOCOL.md §9.1, §9.5 and §10.12 text (the MAY extension, history), with no vector change.
3. Same-process frames: allocation key, regions in paint order, digest, chain check.
4. OOPIF sessions: attachment, regions, digest, chain check, verified under the headed backend.
5. Host suites on both backends. Then a physical check on the Pentium MMX 233 with the 0.5-A client (no client
   change).

To verify locally before relying on it: IntersectionObserver v2 (`trackVisibility`, `isVisible`) on the target,
across OOPIFs, as an additional occlusion gate.

## 11. Second review (Opus, 2026-12-18): findings and changes

| Finding | Verdict | Change in revision 2 |
|---|---|---|
| Actual-target validation | sound with changes | allocation key by session, frame and loader (§3); visual-effect checks at every ancestor (§4.3); any unexpected frame host at the point fails at every level (§5.6) |
| Changes inside a frame without movement | identity plus hit test **not enough** | per-frame visible-state digest at capture and before the hit tests; coherence of regions with the bitmap (§4.2, §5.3); screenshot comparison rejected |
| Race | acceptable only with changes | full re-check after the scroll wait; hit tests innermost first, main last, no awaits before the dispatch; expiry re-checked (§5.5 to §5.7) |
| 0.5 wire compatibility | sound with changes | MAY extension in the protocol text; regions in `paint_order`; frame history defined; REFUSED when the client lacks the frame's image (§2, §4.4, §5.2, §6) |
| Clickjacking | not established in revision 1 | opacity below 1, filters, masks and blend effects at any level remove regions; "stricter than a desktop browser" withdrawn (§4.3) |
| OOPIF sessions | changes | nested auto-attach; workers not used; aggregate cap (§4.1, §7) |

## 12. Implementation notes (D-214)

- **Sessions.** Frames in another process are reached through `BrowserContext.new_cdp_session(frame)`
  (Playwright), not through `Target.setAutoAttach`: Playwright's CDP session API has no message-level session
  ids. A session is opened per out-of-process frame, at most 32 per page load, and detached at the next page
  load. A frame in its parent's process is reached through the parent's session, in an isolated world of
  that frame (`Page.createIsolatedWorld` with its `frameId`). Verified on both backends: `DOM.describeNode`
  of a frame element gives the frame's id; the session of an out-of-process frame has that id as its root.
- **Reading a frame.** It is one script per frame document (`frames.SCAN_JS`). The elements it finds are kept
  in the isolated world and named by `Runtime.getProperties` and `DOM.describeNode`.
- **Occlusion inside a frame at capture.** The frame's own hit test at the centre of each element's first box
  decides. A covered element gets no region.
- **Coherence.** The digest is read again after the frame bitmaps are taken, before the regions are made.
- **Tests.** `server/tests/test_frames_click.py`, with fixtures `server/tests/pages/fclick*.html`.

## 13. Proposal for review: ARIA widget roles as region kinds (all documents)

**Status: approved for the selection roles only and implemented (D-215).** The roles `checkbox`, `switch`,
`radio`, `menuitemcheckbox` and `menuitemradio`, the clipping correction and the diagnostic. The BUTTON roles of
point 1 are deferred.

**Finding (2026-12-18).** On the operator's verification page, the checkbox frame was shown and read, with no
frame-level exclusion. It yielded 0 regions, and no click reached the server. The live frame's DOM could not
be inspected without contacting the site again. Local fixtures show two general causes. Either may apply.
- **ARIA roles.** An element with `role="checkbox"`, `switch` or `radio` and no pointer cursor gets no region, in
  frames and in the main document. D-195 knows `role="button"` and the pointer cursor only.
- **Over-clipping in the frame scan.** An inline box or a `display: contents` box whose computed overflow was
  not visible was taken as a zero-size clip. Corrected (3efdc5c). The main document's converter has an older
  form of it: a positioned link inside an inline `overflow: hidden` span loses its region. To be corrected
  separately.

**Proposal.**
1. **Kinds.** The element's first role token that is a known widget role decides its kind, as ARIA resolves
   roles:
   - `checkbox`, `switch`, `menuitemcheckbox`: CHECKBOX, CHECKED when `aria-checked="true"`;
   - `radio`, `menuitemradio`: CHECKBOX with RADIO, CHECKED as above;
   - `button` (as now), `link` without `href`, `tab`, `menuitem`, `option`, `treeitem`: BUTTON.

   The kinds and flags exist in 0.5 already: no wire change, no client change.
2. **Exclusions**, as for the other kinds: `aria-disabled="true"`, `inert`, `pointer-events: none`, inside a
   link or a native control, not rendered, covered. One region per element. A widget inside a pointer-cursor
   wrapper keeps its own region, above the wrapper's in paint order.
3. **Validation** (main document and frames alike):
   - `kindOf`, `frameKind` and the converter share one role table, so a role changed since the document is
     "another kind" (STALE);
   - `aria-disabled="true"` at the click is REFUSED, as `:disabled` is;
   - `aria-checked` is already in the frame digest. In the main document, a changed state shows in the next
     refresh, as for native checkboxes.
4. **Tests.** Local fixtures, same-origin and cross-origin, both backends:
   - an ARIA checkbox without a pointer cursor: clickable, with CHECKED following `aria-checked`;
   - the role removed, or `aria-disabled` set, after the document: STALE or REFUSED;
   - `aria-checked` flipped inside a frame that did not move: STALE;
   - a widget inside a link or a control: no region.
5. **Records.** A decision amending D-195 (the D9 kinds table), and `D9-INTERACTION.md` §3.2. No site-specific
   rule.

**Optional diagnostic.** One log line per frame document with the counts of elements left out, by reason (kind,
hidden, clipped, covered). For at most 8 elements that have an ARIA widget role, a `tabindex` or a pointer
cursor, the line also gives their tag, role, cursor, `aria-checked`, `aria-disabled`, box and reason. It never
includes text, values or URLs. It would confirm the live cause at the operator's next visit to such a page.
