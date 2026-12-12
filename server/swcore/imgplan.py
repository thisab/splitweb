"""Image planner for protocol 0.4 (C2g g2): the server side of PROTOCOL.md §10.5, the pressure
rule and planner of docs/IMAGES.md §11.4-§11.5, and the rules of D-137 (U1-U5) and
docs/c2/C2G-SERVER-MIGRATION.md §3-§4.

A pure state machine over the session's image table: no sockets, no Chromium, no encoding. The
session (C2g g3) feeds it one document at a time with the document's images in planner order
(glyphs first, then top to bottom), emits the actions it returns between BEGIN_DOCUMENT and the
records, rewrites the records with `substitute`, and reports CLIENT_ERRORs to it.

Terms (PROTOCOL.md §10.5):
- U: the encoded cost of every image the server holds as registered;
- paintable documents: the last ended document, and the one being sent;
- D: the largest decoded cost among registered non-RAW images a paintable document refers to.

The planner keeps U <= A - max(R, D) and count <= max_images after every action, and raises
PlannerBug if an action would break them (a defect of the planner, never of the input).
"""
from dataclasses import dataclass, field
from fractions import Fraction

from . import imgenc as E

TOO_LARGE, CACHE_FULL, UNAVAILABLE, DECODING_FAILED = 1, 2, 3, 4      # §9.10.1
REASONS = {TOO_LARGE: "TOO_LARGE", CACHE_FULL: "CACHE_FULL", UNAVAILABLE: "UNAVAILABLE",
           DECODING_FAILED: "DECODING_FAILED"}
ID_MAX = 0xFFFFFFFF
U32_MAX = 0xFFFFFFFF
GLYPH_SHARE = Fraction(1, 8)        # D-098, D-137 U5
OBJECT_COST = 32


class InvalidLimits(Exception):
    """LIMITS values that break §5.6: the session answers with a fatal UNSUPPORTED_CAPABILITY."""


class PlannerBug(AssertionError):
    """An action would break an invariant of §4 of the C2g plan."""


@dataclass(frozen=True)
class Limits:
    """The image fields of LIMITS (PROTOCOL.md §5.6)."""
    max_images: int
    image_budget: int           # A
    decode_reserve: int         # R
    max_encoded: int
    max_decoded: int

    def __post_init__(self):
        vals = (self.max_images, self.image_budget, self.decode_reserve, self.max_encoded,
                self.max_decoded)
        if any(not isinstance(v, int) or v < 0 or v > U32_MAX for v in vals):
            raise InvalidLimits(f"LIMITS values must be u32: {vals}")
        a, r = self.image_budget, self.decode_reserve
        if self.max_images < 1:
            raise InvalidLimits("max_images must be at least 1")
        if r > a:
            raise InvalidLimits(f"decode_reserve {r} above image_budget {a}")
        if self.max_encoded > a - r:
            raise InvalidLimits(f"max_encoded {self.max_encoded} above image_budget - "
                                f"decode_reserve {a - r}")
        if self.max_decoded > a:
            raise InvalidLimits(f"max_decoded {self.max_decoded} above image_budget {a}")

    @property
    def per_image(self):
        return E.Limits(self.max_encoded, self.max_decoded)

    @property
    def capture_needed(self):
        """False when no image can ever be registered (A - R = 0: B7, B8)."""
        return self.image_budget - self.decode_reserve > 0


@dataclass
class ImageIn:
    """One distinct image of a document. `candidate` is an imgenc.Candidate, or None with
    `reason` saying why there is none (UNAVAILABLE, CACHE_FULL from a capture limit, or
    TOO_LARGE when nothing was captured because A - R = 0)."""
    key: object
    candidate: object = None
    glyph: bool = False
    reason: int = UNAVAILABLE


@dataclass
class Entry:
    image_id: int
    key: object
    codec: int
    encoded_size: int
    decoded_cost: int
    glyph: bool
    last_use: int
    suspect: bool = False       # named by an OUT_OF_MEMORY report (D-137 U3)

    @property
    def encoded_cost(self):
        return 64 + self.encoded_size

    @property
    def needs_decode(self):
        return self.codec != E.RAW


@dataclass
class DocPlan:
    revision: int
    pre_actions: list = field(default_factory=list)  # ("free", id), sent BEFORE BEGIN_DOCUMENT
    actions: list = field(default_factory=list)     # ("free", id) | ("register", id, ImageIn, codec)
    decisions: dict = field(default_factory=dict)   # key -> ("image", id) | ("placeholder", reason)
    records: list = field(default_factory=list)     # per-image records (C2g plan §5.4)
    pressure: bool = False


class Planner:
    def __init__(self, limits, start_id=1):
        if not 1 <= start_id <= ID_MAX + 1:
            raise ValueError("start_id")
        self.lim = limits
        self.entries = {}           # image_id -> Entry (the images the server holds as registered)
        self.bound = {}             # key -> image_id of the usable entry for that content
        self.next_id = start_id
        self.prev_refs = set()      # ids the last ended document refers to
        self.cur_refs = None        # ids the document being sent refers to; None outside one
        self.revision = None
        self.sent_revisions = set()
        self.failed_keys = set()    # content reported DECODE_FAILED (§9.4.3)
        self.pending = set()        # ids to free at the first point the release rules allow
        self.tick = 0
        self.stats = {"decode_no_memory": 0, "cache_overflow": 0, "ignored_reports": 0,
                      "ids_exhausted": 0}
        self.trace = []             # (action, U, D, count) after each action: for tests

    # ------------------------------------------------------------ accounts
    @property
    def in_document(self):
        return self.cur_refs is not None

    def used(self):
        return sum(e.encoded_cost for e in self.entries.values())

    def count(self):
        return len(self.entries)

    def paintable_refs(self):
        return self.prev_refs | (self.cur_refs or set())

    def d(self, refs=None, without=()):
        refs = self.paintable_refs() if refs is None else refs
        return max((self.entries[i].decoded_cost for i in refs
                    if i in self.entries and i not in without and self.entries[i].needs_decode),
                   default=0)

    def room(self, d):
        return self.lim.image_budget - max(self.lim.decode_reserve, d)

    def check(self):
        u, d, n = self.used(), self.d(), self.count()
        if u > self.room(d):
            raise PlannerBug(f"U {u} > A - max(R, D) = {self.room(d)}")
        if n > self.lim.max_images:
            raise PlannerBug(f"{n} images registered, max_images {self.lim.max_images}")
        return u, d, n

    def _emit(self, plan_actions, action):
        plan_actions.append(action)
        self.trace.append((action,) + self.check())

    # ------------------------------------------------------------ release
    def _free(self, image_id, out):
        e = self.entries.pop(image_id)
        if self.bound.get(e.key) == image_id:
            del self.bound[e.key]
        self.pending.discard(image_id)
        self._emit(out, ("free", image_id))

    def _may_free_now(self, image_id):
        """§3.2 rule 7: never an image the document being sent refers to; outside a document,
        never one the last document refers to."""
        if self.in_document:
            return image_id not in self.cur_refs
        return image_id not in self.prev_refs

    def _flush_pending(self, out):
        for i in sorted(self.pending):
            if i in self.entries and self._may_free_now(i):
                self._free(i, out)

    def _freeable(self, exclude=(), previous=True):
        """Ids that may be freed now to make room, in order (D-137 U1): first those no
        paintable document refers to, then (when `previous`) those only the previous document
        refers to; least recently used first within each group, then by id."""
        cur = self.cur_refs or set()
        a = [e for i, e in self.entries.items() if i not in self.prev_refs and i not in cur]
        b = [e for i, e in self.entries.items() if i in self.prev_refs and i not in cur]
        order = lambda e: (e.last_use, e.image_id)  # noqa: E731
        return [e.image_id for e in sorted(a, key=order) + (sorted(b, key=order) if previous else [])
                if e.image_id not in exclude]

    def why_not(self, add_cost, add_d, add_count, exclude=(), previous=True):
        """Why an image of this cost does not fit even when every allowed free is made (D6.2):
        "count" (max_images: no reduction of the image helps), "decoded" (the image's own decoded
        cost raises D so that what is kept no longer fits), or "bytes" (the encoded cost of what
        is kept and of this image exceeds the room: a smaller image can help)."""
        gone = self._freeable(exclude, previous)
        refs = self.paintable_refs()
        n = self.count() - len(gone) + add_count
        if n > self.lim.max_images:
            return "count"
        u = self.used() - sum(self.entries[i].encoded_cost for i in gone)
        d_kept = self.d(refs, without=gone)
        if u + add_cost > self.room(max(d_kept, add_d)):
            return "decoded" if add_d > d_kept and u + add_cost <= self.room(d_kept) else "bytes"
        return "other"

    def _make_room(self, add_cost, add_d, add_count, out, exclude=(), previous=True):
        """Frees the shortest prefix of `_freeable()` after which an image adding `add_cost` to
        U, `add_count` to the count and `add_d` to D fits. Returns False, freeing nothing, when
        it cannot fit even with every allowed free."""
        refs = self.paintable_refs()

        def fits(gone):
            u = self.used() - sum(self.entries[i].encoded_cost for i in gone)
            n = self.count() - len(gone) + add_count
            d = max(self.d(refs, without=gone), add_d)
            return u + add_cost <= self.room(d) and n <= self.lim.max_images

        order = self._freeable(exclude, previous)
        gone = []
        if not fits(gone):
            for i in order:
                gone.append(i)
                if fits(gone):
                    break
            else:
                return False
        for i in gone:
            self._free(i, out)
        return True

    # ------------------------------------------------------------ documents
    def document(self, revision, images):
        """Plans one document, after its BEGIN_DOCUMENT. `images` are the document's distinct
        images in planner order (ImageIn); a key given twice is planned once."""
        if self.in_document:
            raise ValueError("document() while a document is open")
        plan = DocPlan(revision)
        out = plan.actions
        # Before BEGIN_DOCUMENT (outside a document): pending frees the last document does not
        # need. Those it needs wait until after BEGIN_DOCUMENT (the transition, U1; below).
        self._flush_pending(plan.pre_actions)
        self.cur_refs = set()
        self.revision = revision
        self.sent_revisions.add(revision)
        self.tick += 1
        seen, todo = set(), []
        for im in images:
            if im.key not in seen:
                seen.add(im.key)
                todo.append(im)
        lim = self.lim.per_image
        glyph_used = 0                      # encoded cost of this document's glyph images

        def glyph_ok(cost, dc):
            room = self.room(max(self.d(self.cur_refs), dc))
            return glyph_used + cost <= GLYPH_SHARE * room

        def decide(im, what, reason, form=None, image_id=None):
            plan.decisions[im.key] = what
            c = im.candidate
            rec = E.record(c, lim, form, reason) if c is not None else {"kind": None}
            rec.update({"key": im.key, "glyph": im.glyph, "image_id": image_id,
                        "placeholder": REASONS.get(what[1]) if what[0] == "placeholder" else None})
            plan.records.append(rec)

        # 1. images already registered, failed content, images without a candidate. A reused
        # image counts in D from BEGIN_DOCUMENT (§10.5: the document refers to it), so the room
        # it needs must exist at BEGIN: it can come only from images no paintable document
        # needs, freed before BEGIN_DOCUMENT (pre_actions). Ids the document will reuse are
        # never freed.
        will_reuse = {self.bound[im.key] for im in todo
                      if im.key in self.bound and im.key not in self.failed_keys}
        new = []
        for im in todo:
            if im.key in self.failed_keys:
                decide(im, ("placeholder", DECODING_FAILED), "decode failed")
            elif im.key in self.bound:
                e = self.entries[self.bound[im.key]]
                dc = e.decoded_cost if e.needs_decode else 0
                if im.glyph and not glyph_ok(0, dc):
                    decide(im, ("placeholder", CACHE_FULL), "glyph share")
                elif self._make_room(0, dc, 0, plan.pre_actions, exclude=will_reuse,
                                     previous=False):
                    self.cur_refs.add(e.image_id)
                    e.last_use = self.tick
                    glyph_used += e.encoded_cost if im.glyph else 0
                    decide(im, ("image", e.image_id), "reused", e.codec, e.image_id)
                else:
                    decide(im, ("placeholder", CACHE_FULL), "reuse does not fit")
            elif im.candidate is None:
                decide(im, ("placeholder", im.reason), "no candidate")
            else:
                pref = im.candidate.preferred(lim)
                if pref is None:
                    decide(im, ("placeholder", TOO_LARGE), "no eligible form")
                else:
                    new.append([im, pref])
        # the state at BEGIN_DOCUMENT: every reuse counted, nothing of the previous document
        # freed yet
        self.trace.append((("begin", revision),) + self.check())
        # after BEGIN_DOCUMENT: pending frees of images the previous document refers to (U1)
        self._flush_pending(out)
        # 2. pressure rule (IMAGES.md §11.4): the preferred forms against the room left by the
        # images kept for the paintable documents
        kept = [i for i in self.paintable_refs() if i in self.entries]
        u_kept = sum(self.entries[i].encoded_cost for i in kept)
        d_new = max((im.candidate.decoded_cost for im, f in new if f != E.RAW), default=0)
        room = self.room(max(self.d(set(kept)), d_new)) - u_kept
        total = sum(64 + im.candidate.size(f) for im, f in new)
        if total > room:
            plan.pressure = True
            for item in new:
                item[1] = item[0].candidate.pressure_form(lim)
        # 3. top-down admission
        for im, form in new:
            c = im.candidate
            cost = 64 + c.size(form)
            dc = c.decoded_cost if form != E.RAW else 0
            why = "pressure" if plan.pressure else "preference"
            if self.next_id > ID_MAX:
                # D-137 U14: no id is left (§9.4.5: ids never wrap and are never reused)
                self.stats["ids_exhausted"] += 1
                decide(im, ("placeholder", UNAVAILABLE), "ids exhausted")
                continue
            if im.glyph and not glyph_ok(cost, dc):
                decide(im, ("placeholder", CACHE_FULL), "glyph share")
                continue
            if not self._make_room(cost, dc, 1, out):
                cause = self.why_not(cost, dc, 1)
                self.stats["no_room_" + cause] = self.stats.get("no_room_" + cause, 0) + 1
                decide(im, ("placeholder", CACHE_FULL), "does not fit (" + cause + ")")
                continue
            iid = self.next_id
            self.next_id += 1
            self.entries[iid] = Entry(iid, im.key, form, c.size(form), c.decoded_cost, im.glyph,
                                      self.tick)
            self.bound[im.key] = iid
            self.cur_refs.add(iid)
            glyph_used += cost if im.glyph else 0
            self._emit(out, ("register", iid, im, form))
            decide(im, ("image", iid), why, form, iid)
        return plan

    def end_document(self):
        """After END_DOCUMENT: the document becomes the last one. Returns the frees now allowed
        (to be sent after END_DOCUMENT)."""
        if not self.in_document:
            raise ValueError("end_document() without a document")
        self.prev_refs = self.cur_refs
        self.cur_refs = None
        out = []
        self._flush_pending(out)
        return out

    # ------------------------------------------------------------ client reports (§3.4)
    def cache_overflow(self, image_id):
        """CLIENT_ERROR CACHE_OVERFLOW: the client refused the registration. Returns True when
        it named a registered image (which then leaves U: §10.5 "after a refusal")."""
        e = self.entries.get(image_id)
        if e is None:
            self.stats["ignored_reports"] += 1
            return False
        self.stats["cache_overflow"] += 1
        del self.entries[image_id]
        if self.bound.get(e.key) == image_id:
            del self.bound[e.key]
        self.pending.discard(image_id)
        self.trace.append((("refused", image_id),) + self.check())
        return True

    def out_of_memory(self, subject):
        """CLIENT_ERROR OUT_OF_MEMORY, whose subject is an image id or a revision (D-137 U3).
        Returns (image_matched, revision_matched, frees allowed now). U never decreases."""
        image = subject in self.entries
        if image:
            e = self.entries[subject]
            e.suspect = True
            if self.bound.get(e.key) == subject:
                del self.bound[e.key]
            self.pending.add(subject)
        out = []
        if image and not self.in_document:
            self._flush_pending(out)
        revision = subject in self.sent_revisions
        if not image and not revision:
            self.stats["ignored_reports"] += 1
        return image, revision, out

    def decode_failed(self, image_id):
        """CLIENT_ERROR DECODE_FAILED (§9.4.3): the content is never sent again in the session;
        the id is freed as soon as the release rules allow. Returns the frees allowed now."""
        e = self.entries.get(image_id)
        out = []
        if e is None:
            self.stats["ignored_reports"] += 1
            return out
        self.failed_keys.add(e.key)
        if self.bound.get(e.key) == image_id:
            del self.bound[e.key]
        self.pending.add(image_id)
        if not self.in_document:
            self._flush_pending(out)
        return out

    def decode_no_memory(self, image_id):
        """CLIENT_ERROR DECODE_NO_MEMORY: counted only; the image stays registered."""
        if image_id in self.entries:
            self.stats["decode_no_memory"] += 1
        else:
            self.stats["ignored_reports"] += 1


HEADER_FIELDS = ("object_id", "parent_id", "paint_order", "header_flags", "clip")


def substitute(records, decisions, draw_image, draw_mask, placeholder_op):
    """The document's records with image keys replaced by ids. A DRAW_IMAGE whose image is not
    sent becomes an IMAGE_PLACEHOLDER with the same header and destination (§9.10.1); a
    DRAW_MASK whose mask is not sent is left out (§9.9.2: the client draws nothing). Records
    whose key has no decision are a caller error."""
    out = []
    for r in records:
        op = r["op"]
        if op not in (draw_image, draw_mask):
            out.append(r)
            continue
        what = decisions[r["image_id"]]
        if what[0] == "image":
            out.append(dict(r, image_id=what[1]))
        elif op == draw_image:
            p = {k: r[k] for k in HEADER_FIELDS if k in r}
            p.update(op=placeholder_op, dest=r["dest"], reason=what[1])
            out.append(p)
    return out
