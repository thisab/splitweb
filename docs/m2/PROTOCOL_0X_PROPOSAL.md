# Proposal: one experimental protocol version (0.x)

Status: **accepted 2026-12-08 (D-114) and implemented as protocol 0.1.** Review answers:
restart at 0.1; unknown opcodes and TLV types become violations, with unknown capability
values defined separately (`PROTOCOL.md` §5.10); the navigation controls are baseline;
scroll and masks are merged before their implementation, marked "specified, not
implemented". The checkpoints named 1.2-S and 1.2-M below are now 0.x-S and 0.x-M
(ROADMAP). The 1.2 candidate and the scroll and mask proposals it names were removed
after the merge; they are in Git up to `9391363`.

## 1. Motivation

- Splitweb has no installed base. Every client and server is built from this repository.
- Yet the protocol keeps 1.0 and 1.1 compatible, and the 1.2 candidate adds a third
  level. That costs work in every component:
  - version rules in the specification;
  - version checks in four decoders;
  - a deferred `HELLO`;
  - test switches that emulate older peers;
  - mixed-version vectors;
  - a compatibility section in each new proposal.
- The protection this buys is for clients that do not exist.

## 2. Proposal

**One current protocol, numbered 0.N.**
- `docs/PROTOCOL.md` describes one version, the current one. It has no "(1.1)" markers,
  and no rules for what an older peer may use.
- Each breaking change increments N. While the series is 0, any change may break:
  layouts, opcodes, rules.

**Exact version match, explicit rejection.**
- The preamble (§6.3) keeps its frozen format and magic. Only the rule changes:
  - A server accepts a client preamble only with exactly its own major and minor
    (0.N).
  - Otherwise it answers status 1 `VERSION_UNSUPPORTED`, with its own version and a
    reason such as `server speaks 0.4, client 0.3: update the client`, and closes.
  - A client that receives status 0 with another version closes the connection (as
    today: `VERSION_NOT_OFFERED`).
  - There is no negotiated minimum, so a session never runs at an older level.
- Builds of the 1.x series and 0.x builds reject each other cleanly through the same
  frozen preamble: different major, status 1, readable reason. The Win32 client
  already reports the reason.

**Kept unchanged:**
- **Capability negotiation** (`HELLO`/`HELLO_ACK`, `FEATURES`, formats, charsets,
  faces). Features describe what a client can do, not which version it speaks.
  - `DOWNLOADS` stays a feature: a client may have no way to save files.
  - `NAVIGATION_CONTROLS` existed only to guard 1.1 messages. It becomes baseline: a
    server always accepts `FORWARD`, `RELOAD` and `STOP`. Its id stays reserved.
  - Scroll (8), masks (9) and 2-bpp masks (10) stay features: a client may lack them.
- **Resource limits** (`LIMITS`, budgets, image cache, message sizes), with the integer
  and overflow rules of §11 and of the 1.2 candidate §6.
- **Strict validation and graceful failure,** in all decoders.
- **Test vectors,** for the current version only, with the existing generator
  (`vecasm.py`) and the three-way checks (Python reference, libsplitweb, encoders).

**Simplified:**
- **`HELLO` right after the client preamble,** with all its features. The wait for the
  server's preamble (§6.4, one round trip) goes away: an unaccepted version ends the
  connection anyway.
- **D-107 rules that depended on the session version apply always.** For example,
  repeated violations count in every session. The overflow check applies to all formats
  already.
- **Unknown opcodes and TLV types (question for review).** With an exact match they can
  only come from a defect or an experiment. Recommended: they become
  `PROTOCOL_VIOLATION`, except in the platform and experimental ranges, which must be
  enabled by a feature. That is stricter, and removes skip paths. Alternative: keep the
  skip rules as they are.

**Scroll and masks.** The 1.2 candidate (`docs/m2/PROTOCOL_1_2.md`, D-106, D-107) moves
into `PROTOCOL.md`:
- as features 8–10, with opcodes `SCROLL_TO` 0x0208 and `DRAW_MASK` 0x0306, and formats
  MASK1 8 and MASK2 9;
- without its §8, "Backward compatibility", and without "only in 1.2 sessions".

Its sections stay marked "specified, not implemented" until 1.2-S and 1.2-M are
implemented and accepted. Those checkpoints keep their content and acceptance
criteria, renamed (for example 0.x-S and 0.x-M).

**History in Git, not as requirements.** The texts of 1.0 and 1.1 are in Git, at the
commits that froze them. The SCROLL, MASK and 1.2 proposal documents are removed when
their content is merged, with a note naming the last commit that has them.
`DECISIONS.md` keeps every entry; later entries supersede earlier ones.

## 3. Migration (after approval; each step tested on the host)

1. **Specification.**
   - PROTOCOL.md 0.1: §6.2 rewritten (0.x rules above), §6.3 status-1 wording, §6.4
     `HELLO` timing, the "(1.1)" markers removed (20 places), §5.9 rules simplified, the
     1.2 content merged.
   - IMPLEMENTING_A_CLIENT.md and the platform profiles updated.
   - A DECISIONS entry.
2. **Vectors.**
   - Version bytes changed in the 12 vectors with preambles.
   - 25–28 removed (1.1 client with 1.0 server, 1.0 session with 1.1 features, 1.0
     client with 1.1 server, 1.0 client with 1.1 messages).
   - 23–24 kept as the handshake vectors.
   - The `minor` metadata of the vector files removed.
   - The planned vectors 37–58 renumbered into the same set.
3. **Python reference** (`refclient`): `FEATURE_MINOR`, the negotiated minimum, the
   `minor` session argument and the "later minor" diagnostics removed; the exact-match
   check added.
4. **libsplitweb:**
   - `SW_P_FEATURE_LATER` and its check removed;
   - the preamble check becomes equality;
   - `minor` in the parameters becomes the build's version;
   - the tests adjusted (about 19 lines refer to versions).
5. **Servers** (`server/swcore`, synthetic server, `check.py`):
   - `--minor` and `FEATURES_11` removed;
   - the version-dependent feature filter removed;
   - exact match.
6. **Win32 client:**
   - `offered()` without the version condition;
   - `HELLO` sent with the preamble;
   - fixtures written with the current preamble (`gen_scenes.py` writes 1.0 today);
   - the NV script (1.0 server) removed.
7. **One short hardware job** (network script and T1) at the end, on approval, under
   the existing storage restrictions.

The 1.2-S and 1.2-M implementation checkpoints then follow on 0.x, in the order already
planned.

## 4. Estimated simplification

Counted on the current tree; approximate.

| Area | Removed or simplified |
|---|---|
| PROTOCOL.md | §6.2 from 3 rules to 2; 20 "(1.1)" markers; 2 rules in §5.9; one paragraph in §6.4 |
| 1.2 candidate | §8 "Backward compatibility" and 16 version-dependent lines; the document itself after the merge (498 lines) |
| Vectors | 4 of 36 removed; no version metadata; future features need no mixed-version vectors |
| Python reference | about 30–40 lines (version tables, negotiated minimum, diagnostics); about 10 test lines |
| libsplitweb | about 15–25 lines in the decoder and header; about 19 test lines; one problem code |
| Servers | about 20 lines in `swcore`; `--minor` in two tools |
| Win32 client | about 15 lines (`offered()`, deferred `HELLO`); one script (NV); a 1.0 fixture preamble |
| Connection time | one round trip fewer (`HELLO` no longer waits) |
| Each new feature | no "defined in" minor, no older-peer rules, no compatibility section, no mixed-version vectors |

The code saving is modest: the compatibility code is small and well contained. The main
gain is in specification and review work for each future change (1.2-S, 1.2-M, 3.4 and
later). It also removes a class of tests that exist only to emulate peers nobody runs.

## 5. Risks and limits

- **Mismatched builds.** A client and a server of different 0.x versions cannot talk at
  all. This is intended. The rejection message names both versions. The manual packages
  (`build/manual-net`) must be rebuilt with each protocol change.
- **When to return to compatibility.** When there are installed clients that cannot be
  rebuilt with the server, a 1.0 (or later major) is frozen, and the minor-version rules
  of today's §6.2 return. The frozen preamble keeps that path open.
- **Recorded results.** Hardware results and benchmarks recorded under 1.0 and 1.1 stay
  valid as records. Their streams are not replayed against the new version.

## 6. Questions for review

1. Should the version restart at 0.1, or continue as, for example, 0.12, to keep a link
   with 1.1 and 1.2?
2. Should unknown opcodes and TLV types become violations (recommended) or keep the
   skip rules?
3. Should `NAVIGATION_CONTROLS` become baseline (recommended), or stay a feature?
4. Should the scroll and mask sections be merged before or after their implementation
   checkpoints? Recommended: before, marked "not implemented", so that one document is
   current.
