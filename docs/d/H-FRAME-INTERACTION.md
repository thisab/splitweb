# H phase 2: clicks inside frames (design)

Status: **proposal for review; nothing implemented.** It follows D-212 (phase 1: frame content as bitmaps, never
clickable) and the independent review of 2026-12-18, which asked for frame identity and an in-frame hit test rather
than a check of the outer frame's geometry. Text entry inside frames is not part of this phase (§8).

## 1. Scope and boundaries

In scope: a click from the user on a link, button or checkbox drawn inside a frame that D-212 shows. The server
validates the actual element under the point at every level of the frame chain. It dispatches the click only if
every check passes, and otherwise answers STALE or REFUSED, as for the main document.

Unchanged boundaries:
- the 0.5 wire format and the released 0.5-A client;
- identity stays honest (D-007), and nothing solves or automates a challenge;
- the sandbox and the network guard (D-092) are unchanged;
- one tab per session; scripts run only in isolated worlds (D-192);
- no logic for particular sites.

Out of scope here: text entry in frames, `<object>`/`<embed>`, frames that D-212 does not show (placeholder,
omitted, hidden, clipped), and transformed frames (§4.3).

## 2. Is a wire-format change needed? No

A click inside a frame fits the 0.5 messages as they are:
- regions of the existing kinds LINK, BUTTON and CHECKBOX, sent above the frame bitmap, as §9.5 allows
  ("its descendants' regions are still sent, above the image");
- `target_node` is opaque to the client, and the server chooses it per element (§9.5). An element inside a frame
  gets a value like any other. A new frame load within the same main page load gives new values. §9.5 allows
  that ("never reuses a value for another element");
- `CLICK` already carries the target, the layer, the point and the scroll;
- the results OK, STALE and REFUSED keep their meaning.

What changes is the server's obligation text in PROTOCOL.md:
- §10.12 step 4 has to state the frame chain (§5 below);
- §9.1 or §9.5 has to say that an element's page load includes the loads of the frames that contain it.

A 0.5 client behaves the same either way. The recommendation is therefore a compatible text revision of 0.5,
recorded in a decision, with no version change and no vector change. This needs the operator's agreement. The
protocol-first rule applies: the PROTOCOL.md text comes before the code.

**Optional, separate 0.6 proposal: not required for this phase.** A region flag IN_FRAME plus the frame's host,
so that a client can show "inside a frame from example.org" before the click. This changes the wire (a flag bit,
and `text` for BUTTON/CHECKBOX, which 0.5 requires to be empty). Its value is that it informs the user. It is not
needed for safety, because every check is done by the server. It is proposed only if the operator wants that notice.

## 3. Frame identity

A target inside a frame is held by the server as a chain, never sent:

    main load:  (main frameId, main loaderId)
    level i:    (owner backendNodeId in the parent document, child frameId, child loaderId, session)
    element:    backendNodeId in the innermost document

- `session` is the CDP session of the document. backendNodeIds of an out-of-process frame (OOPIF) belong to its
  own target, and may repeat values of the main target.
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
  `Target.setAutoAttach {autoAttach, waitForDebuggerOnStart: false, flatten: true}` on the page session, each OOPIF
  gets its own session, and there `DOMSnapshot.captureSnapshot` and `Page.createIsolatedWorld` run as on the main
  page. All of these are confirmed in `browser_protocol.json`. Sessions are attached only with `--frames show` and
  INTERACTION, and are detached at every new main page load.

### 4.2 Which frames
Only frames whose D-212 state is "shown": the user sees their pixels. Placeholders, omitted frames (the future
filter of ROADMAP section I), hidden and clipped frames get no regions, at any depth.

### 4.3 Geometry
- A child box is mapped to page coordinates as: owner content box (border box minus `clientLeft`/`clientTop` and
  padding), plus the box in the child, minus the child document's scroll offset.
- The result is clipped to the owner's content box and to every clip of the owner's ancestors, as main-document
  regions are clipped.
- An owner with a transform other than a translation gets no regions inside, because the mapping would be
  approximate. The bitmap is still shown.

### 4.4 Kinds and caps
- LINK, BUTTON and CHECKBOX, by the D-195 rules applied in the child document.
- No TEXT_INPUT (§8): text fields inside frames, password fields included, get no region, so nothing can be
  entered in them and a click on them is REFUSED at step 3.
- Frame regions are counted in the 512-per-document cap, after all main-document regions, with a per-frame cap
  of 128.

## 5. Click validation (the stale-target protection)

This extends §10.12 step 4 for a target inside a frame. Every check below is done immediately before the dispatch,
with no other work in between. Any failure is STALE, preceded by a refresh, unless it says otherwise.

1. **Main page load**, as now (step 4.1).
2. **Frame chain**, outermost first, for every level:
   - the owner element exists, is connected and rendered, is not `visibility: hidden`, has opacity above 0, and
     still shows the same child frameId;
   - the child's loaderId is unchanged (a frame that navigated by itself: STALE with a refresh, which then shows
     the frame's new content);
   - the owner's content box is within 1 px of the box used for the document's regions, and has no non-translation
     transform.
3. **Element**, in the innermost document's isolated world: connected, rendered, same kind, not disabled (steps
   4.2 and 4.3 as now; not disabled is REFUSED).
4. **Scroll.** The main scroll is restored and read back as now (step 4.4.1). The frame's own scroll is never
   changed by the server: it must be within 1 px of the captured one, else STALE.
5. **Hit test, per level.** At the viewport point:
   - in the main document, `elementFromPoint` (composed tree) MUST be the level-1 owner element itself. Anything
     covering it fails, and so do the owner's border and padding: the point must lie in its content box;
   - the point is mapped into the child's own viewport: minus the owner's content-box origin, measured in the
     parent's viewport (`elementFromPoint` takes viewport coordinates, so the child's scroll needs no correction);
   - in the child, `elementFromPoint` MUST be the next owner, or, at the last level, the target or a descendant of
     it in the composed tree.

   The first case reuses the D-212 check: today "a frame is at the point" ends the click. With a chain, that
   frame is expected and checked as an owner.
6. **Dispatch.** `Input.dispatchMouseEvent` press and release at the main viewport point on the page session.
   Chromium routes it to the frame, including an OOPIF: this was observed in the investigation. The hit test of item
   5 and the dispatch follow each other with no other work.

### Remaining race
For an OOPIF, the checks of item 5 run in two processes. A frame could change between its check and the
dispatch. The window is the same order as for the main document (one CDP round trip per level). The click is
the user's own, at the place the user saw. This race is documented, not removed. A change seen afterwards is
reported by the comparison of step 6 (refresh).

### What is not checked, by design
- Pixels inside a frame can change without any layout change (D-212 point 6). The element check catches a changed
  target, not a changed picture of it.
- Clickjacking by a transparent frame: frames with opacity 0 or `visibility: hidden` are not shown (D-212), so
  they get no regions. This is stricter than a desktop browser.

## 6. Completion
- A click in a frame that navigates the main frame (`target=_top`, a form posted to `_top`) is a navigation, as now.
- `window.open` and `target=_blank`: as now (D-195 point 5).
- A navigation of the frame itself: the page settles, and the capture and the comparison report a refresh
  (SAME_PAGE). The frame's elements get new `target_node` values.
- Child sessions that detach (frame removed, process gone) drop their chains. A click on them is STALE.

## 7. Costs and budgets
- No new bitmap work: frame pixels are those of D-212.
- One snapshot per OOPIF per capture, bounded by the D-212 frame cap (16) and by the depth cap. Snapshot sizes are
  capped like the main one. A frame over the cap gets no regions.
- Memory: one session per OOPIF. Under the headed backend, OOPIF processes exist already. Attaching adds no
  process.
- The future filter (ROADMAP section I) acts before all of this: an omitted frame gets no session use, no
  snapshot and no regions.

## 8. Text entry inside frames (deferred)
Not in this phase. It would need focus and value checks across sessions (§10.12 step 5, `DOM.focus` does not
reach OOPIFs, as the investigation showed) and a password guard per frame. It will be proposed separately after
clicks are validated.

## 9. Tests (local fixtures, both backends)
- A link and a button in a same-origin frame, in a cross-site frame (OOPIF under headed), in a nested frame and in
  `srcdoc`: OK, and the page's handler ran inside the frame.
- An element covering the frame at the point; a frame moved or resized after the document; a frame that
  navigated; a frame scrolled by itself; an element removed inside the frame; an owner given a transform: STALE.
- A disabled button in a frame: REFUSED.
- Frames hidden, opacity 0, clipped, placeholder, over the cap, deeper than 3: no regions.
- Regions clipped to the owner's content box; the 512 and 128 caps.
- The 0.5 conformance and vector checks unchanged; the synthetic 0.5 client clicks frame regions without change.

## 10. Order of work, after approval
1. A decision recording this design, and the operator's choice on §2: a 0.5 text revision, plus or minus the 0.6
   notice.
2. PROTOCOL.md §9.5 and §10.12 text.
3. Same-process frames: regions and the chain check.
4. OOPIF sessions: regions and the chain check, verified under the headed backend.
5. Host suites on both backends. Then a physical check on the Pentium MMX 233 with the 0.5-A client (no client
   change).
