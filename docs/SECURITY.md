# Transport security

This document records the transport protection of Splitweb connections. `PROTOCOL.md` §6.1
defines the channel of this version: plaintext TCP on a trusted network isolated by its
operator (D-140, D-142). Decisions are recorded in `DECISIONS.md` (D-040 to D-043, D-051,
D-055, D-140, D-142). **No secure channel is implemented**; §1 to §4 and §6 are the requirements
and the plan for a possible later secure channel, kept as reference. Every build speaks the
plaintext transport only (§5): it has no confidentiality, no authentication and no integrity
beyond TCP checksums, and it must not be exposed to untrusted networks.

**Deployment model (D-140, 2026-12-11).** The primary deployment environment is a trusted LAN,
isolated by its operator. On such a network plaintext transport is acceptable and is not, by
itself, a release blocker; the transport protection planned below (§3–§6) is a deferred
investigation, not a mandatory commitment (D-043's release prerequisite is superseded). Transport encryption cannot compensate for a
compromised legacy operating system: the client machine is an unpatched endpoint whatever the
transport. Direct exposure to untrusted networks and the use of sensitive credentials through
Splitweb are discouraged. Structural validation, bounds checking, memory safety, resource
accounting and the server's protections are unchanged. `PROTOCOL.md` §6.1 reflects this model
since D-142 (2026-12-11); the explicit plaintext opt-in at both ends (§5) is unchanged. The
requirements below are the reference for a possible later secure channel.

## 1. What must be protected

A Splitweb session carries:
- everything the user browses: page text, images, URLs and titles;
- every input event: clicks and addresses, and later form fields, including passwords
  typed into pages;
- the session parameters: preamble, capabilities and features.

The server holds the user's browser profile, with cookies and logged-in sessions.

| Threat | Consequence without protection |
|---|---|
| passive observer on the LAN or Wi-Fi bridge | reads everything the user sees and types |
| active attacker on the path | injects or alters documents (phishing inside a trusted client), alters clicks and navigation, downgrades negotiated features |
| unauthorized client | drives the server's browser with the user's cookies: full access to the user's accounts |
| impersonated server | the client displays attacker content and sends the user's input to the attacker |

## 2. Requirements of a future secure channel

These are not requirements of current deployments, which use the plaintext transport (§5).

1. **Authenticated encryption** of all application traffic in both directions, from the
   first byte of the preamble on.
2. **Mutual authentication**: the server only serves clients holding a valid key; the
   client only talks to a server holding its key.
3. **Pre-shared keys**: each client has its own key, randomly generated with at least 256
   bits of entropy. Keys are independent of each other and can be revoked one at a time.
   No passwords, certificates or public-key infrastructure are required.
4. **Suitable for 486-class hardware**: the handshake and the bulk cipher must run in
   acceptable time on a 486DX-class CPU (D-064), and fit in its memory.
5. **No dependency on the operating system's TLS** (Schannel on Windows, and its
   equivalents): legacy systems have obsolete or no TLS. The cryptographic code ships with
   the client.
6. **No downgrade**: no automatic fallback to plaintext, no negotiation of weaker
   modes, no 0-RTT data.
7. **Authenticated data only**: no application byte reaches the protocol decoder
   (libsplitweb) before the channel has authenticated it. The handshake must be complete
   with mutual authentication first.

## 3. Candidate protocols

Two protocol families are evaluated **side by side** (D-055), each from existing, tested
implementations surveyed in §6.1: TLS 1.3 with an external PSK (§3.1) and the Noise
Protocol Framework with a PSK (§3.2). Neither is a fallback for the other. In both,
**forward secrecy is preferred**: a mode with an ephemeral X25519 exchange is chosen if its
memory and handshake cost meet the targets of §6 (D-051).

### 3.1 TLS 1.3 with a PSK and ChaCha20-Poly1305

Two key exchange modes: `psk_ke` (below) and `psk_dhe_ke`, which adds an X25519 exchange.

- **TLS 1.3** (RFC 8446) with an **external PSK**. The PSK mode is `psk_ke` (PSK only,
  no Diffie-Hellman), via the `psk_key_exchange_modes` extension, and the cipher suite is
  `TLS_CHACHA20_POLY1305_SHA256`. No certificates, no signatures, no big-number
  arithmetic: the handshake needs SHA-256, HMAC/HKDF and the AEAD only.
- ChaCha20-Poly1305 uses only 32-bit additions, rotations and XORs. Unlike AES, it needs
  no table lookups that leak timing, and no hardware support.
- **Mutual authentication** comes from the PSK: the client proves knowledge of the key
  with the PSK binder, the server with its Finished message.
- **Configuration**:
  - `early_data` is never offered or accepted (no 0-RTT);
  - the server sends no session tickets, so resumption keys never need storing;
  - the PSK identity is the client's key id;
  - an ALPN value (`splitweb/1`) is a candidate, to bind the channel to this protocol.
- The guidance of RFC 9257 on external PSKs applies: one key per client, never shared
  between clients or between client and server roles.

**Strengths of TLS.** It is a widely reviewed protocol with test suites and independent
implementations. Its PSK subset is small, and a standard protocol allows the server side
to use a mature library. Its record layer and handshake are large compared with Noise,
and the available implementations are large general-purpose libraries (§6.1).

### 3.2 Noise Protocol Framework with a PSK

The Noise Protocol Framework (public-domain specification, revision 34) defines handshake
patterns built from Diffie-Hellman operations, with a `psk` modifier that mixes a
pre-shared symmetric key into the handshake. Candidate patterns, to be chosen in the
evaluation:

- `NNpsk0`: ephemeral X25519 on both sides and the PSK; mutual authentication by the PSK
  alone, forward secrecy from the ephemeral keys. The closest equivalent of TLS
  `psk_dhe_ke`.
- `KKpsk0` or `XXpsk3`: add static X25519 keys, if the evaluation finds a reason to
  authenticate with key pairs as well as the PSK.

Cipher suite: `25519_ChaChaPoly_SHA256` or `25519_ChaChaPoly_BLAKE2s`, ChaChaPoly being
the IETF ChaCha20-Poly1305 construction. Every Noise handshake performs at least one DH
exchange per side, so Noise has no equivalent of the cheaper `psk_ke`.

**Strengths and costs.** The handshake is one round trip, needs no negotiation, no
certificates, no ASN.1 and no extension parsing, and the transport framing is a 2-byte
length plus an AEAD message. Noise specifies only the handshake and message encryption:
the record framing (Noise messages are at most 65535 bytes), message ordering, rekeying
and the prologue binding (for example to `splitweb/1`) must be specified by this project
on top of it, and that profile needs its own review. A Noise implementation can be a
complete library (noise-c) or a thin handshake layer over a primitive library (Monocypher,
TweetNaCl). The second option means writing the Noise state machine in this project,
which is only acceptable if no suitable tested implementation exists and the code is
checked against the official test vectors (§6.1).

### Known limitations of PSK-only (`psk_ke`)

- **No forward secrecy.** Anyone who records the traffic and later obtains the key can
  decrypt every past session made with it. Mitigations: rotate keys, and revoke a key as
  soon as the client machine is lost or disposed of. The `psk_dhe_ke` mode (PSK plus
  X25519) restores forward secrecy at the cost of one elliptic-curve operation per side
  per handshake. Its cost on a 486 is measured in the evaluation.
- **The key id is sent in clear** in the ClientHello, so an observer learns which client
  is connecting (not what it does).
- **A stolen key fully impersonates its client** until revoked. Legacy systems have no
  protected key storage (§4).
- **Weak client randomness** does not break confidentiality in `psk_ke`: traffic keys
  also depend on the server's random value. It could still let an attacker replay a
  handshake prefix. Entropy on the client is evaluated (§6).

## 4. Keys

- **Generation**: on the server, with the OS's cryptographic random generator, 256 bits.
  A server command creates a key with a key id and a human label (for example
  "living-room 486"). It shows the key once, in a form that is easy to type (base32 in
  groups, with a checksum), and writes it to a file for transfer on removable media.
- **Server storage**: a key file readable only by the server's user, listing each client's
  key id, label, key and creation date. **Revocation** removes the entry and closes any
  open session that used it. Revocation never affects other clients.
- **Client storage**: a key file next to the client, not in the INI file. Windows 9x has no
  file permissions and no protected storage, so anyone with access to the machine can copy
  the key. That limitation is documented, and the machine itself must be trusted.
  Options to evaluate: obfuscation (not protection), and a passphrase-wrapped key, at the
  cost of typing a passphrase at each start.
- **Rotation**: a new key can be added before the old one is revoked, so a client can be
  switched without downtime.

## 5. Plaintext transport

- The channel of this version (`PROTOCOL.md` §6.1, D-142), for a **trusted network isolated by
  its operator** (a private LAN, an emulator's user-mode network, a test VLAN, loopback). It has
  no confidentiality, no authentication and no integrity beyond TCP checksums: anyone on the
  path can read, alter or inject traffic, and any host that can reach the server can drive it.
  It must never be exposed to untrusted networks, and sensitive credentials should not be
  entered through it. The wording "development plaintext" in older text and in some program
  output is historical.
- It must be **enabled explicitly at both ends**:
  - on the server, by a command-line option that names the risk; it is not available
    from a configuration file default;
  - on the client, by the `transport=plaintext` setting in the `[network]` section of the INI
    file or in Settings, Connection; there is no build option.

  Neither side ever falls back to it automatically. A secure client never connects to a
  plaintext server, and the reverse.
- A server in plaintext mode binds to loopback unless an address is given explicitly; its
  start banner names the unencrypted channel, it warns when listening on all interfaces, and
  it logs every connection with the peer address. It does not load a user browser profile: each
  client session gets its own Chromium instance with a new temporary profile (Playwright
  `launch` without a user data directory), closed when the session ends. Within one session
  cookies and other site state persist across navigations.
- History: milestone 2.5 used this mode on an isolated test network (an emulator's private
  network, or the LAN segment of the physical test machine while it was isolated), when it
  was still restricted to development (D-042, superseded in part by D-140 and D-142).

## 6. Security evaluation milestone

A dedicated milestone (`ROADMAP.md`, 2.6) was planned to decide the production transport before any
client is used outside a test network (D-043). Under D-140 and D-142 it is a deferred
investigation, not a release prerequisite. **It would begin with a library and protocol survey**
(§6.1), and only then builds and measures the shortlisted candidates (§6.2). This
document is a plan: no cryptographic code or library is integrated, and no security
benchmark is run, before that milestone.

### 6.1 Library and protocol survey

The survey separates two kinds of component:

- **Complete secure transport implementations**: the handshake, key schedule, record
  layer and state machine of a specified protocol, ready to use. They are preferred.
- **Cryptographic primitive libraries**: X25519, ChaCha20, Poly1305, hashes. Using one
  means the handshake and record protocol are implemented by this project on top of it.
  That is a last resort for a specified protocol (Noise), checked against its official
  test vectors, and excluded for TLS. A new handshake or record protocol is not designed.

Candidates to assess, at least:

| Candidate | Kind | Protocol | License (as published) | First observations, to verify in the survey |
|---|---|---|---|---|
| **wolfSSL** | transport | TLS 1.3 with PSK modes, ChaCha20-Poly1305, X25519 | GPL or commercial | written in ANSI C, with recent C89 compliance work and a TLS 1.3-only footprint profile, per its README. **GPL is incompatible with distributing the client under MIT**, so it is usable only under a commercial license; included as a technical reference point |
| **Mbed TLS** | transport and primitives | TLS 1.2 and 1.3 | Apache-2.0 OR GPL-2.0-or-later | "mostly written in portable C99" and needs a C99 toolchain, per its README. TLS 1.3 external PSK modes and OpenWatcom's C99 coverage are to be verified |
| **BearSSL** | transport and primitives | TLS 1.0 to 1.2 only, **no TLS 1.3** | MIT | version 0.6; claims high portability and a minimal footprint (about 20 KB code and 25 KB RAM for a minimal server); PSK cipher suites not listed. Not a TLS 1.3 candidate; its constant-time ChaCha20, Poly1305 and X25519 code is a candidate primitive source |
| **noise-c** | transport | Noise | MIT | per its documentation: ChaChaPoly and AESGCM, 25519 and 448, BLAKE2s/b and SHA-256/512; specification **revision 30** with the old `NoisePSK` prefix, which predates the `psk` modifiers of the current revision; built with autotools for GNU/Linux first. Maintenance status and compatibility with current-revision peers are to be verified |
| **Monocypher** | primitives | (for a Noise handshake layer) | CC0-1.0 or BSD-2-Clause | version 4.0.3; X25519, ChaCha20 and XChaCha20, Poly1305, BLAKE2b; compiles as C99. Whether it provides the IETF ChaCha20-Poly1305 construction that Noise's ChaChaPoly needs is to be verified |
| **TweetNaCl** | primitives | (for a Noise handshake layer) | public domain | very small; Curve25519, XSalsa20-Poly1305 and SHA-512. Its AEAD is not Noise's ChaChaPoly, so it would supply X25519 at most; speed on a 486 is to be measured |
| **Python server side** | transport | TLS 1.3 PSK; Noise | PSF-2.0 (`ssl`); Noise libraries to survey | Python 3.13 added TLS-PSK callbacks to `ssl.SSLContext`; whether they negotiate TLS 1.3 external PSKs is verified, not assumed. A Python Noise implementation interoperable with the client's is needed for §3.2 |

Others found during the survey are added with the same assessment.

Each candidate is assessed on:

| Criterion | What is recorded |
|---|---|
| **Licensing** | license, redistribution in the client binary under the project's MIT model, notices required (D-025, D-037). Copyleft code is not linked into the client |
| **OpenWatcom feasibility** | C language level required (C89, C99 features used), compiler extensions, 64-bit integer use, build system; whether it builds with OpenWatcom v2 for 32-bit Windows 95, and what a 16-bit build would need |
| **486DX-class CPU** | no instructions newer than the 486 (x87 allowed, D-064; no MMX or SSE); no assumption of hardware crypto. Cryptographic code is integer code in practice; floating point in it is recorded |
| **PSK authentication and forward secrecy** | the PSK modes or patterns supported; whether forward secrecy is available with the PSK |
| **AEAD algorithms** | ChaCha20-Poly1305 (IETF), others |
| **Code size, RAM and stack** | as published, then measured in §6.2 |
| **Configurable buffers** | record or message buffer sizes, whether they can be reduced to fit the targets, and copies made per record |
| **Maturity and maintenance** | age, release history, recent activity, deployment |
| **Security review** | audits, published vulnerabilities and how they were handled, test suites and conformance vectors (RFC 8448 traces for TLS 1.3, the Noise test vectors) |
| **Entropy needs** | randomness required per handshake (ephemeral keys, nonces), the interface for supplying it, behavior with weak randomness, and how a Windows 95/98/ME client can seed it |

### 6.2 Evaluation of the shortlist

| Question | Method |
|---|---|
| **Build**: does the shortlisted implementation build for 32-bit Windows 9x (and later 16-bit targets) with OpenWatcom? | build each one; record its language level, dependencies and configuration footprint |
| **Licensing** | confirmation of §6.1 for the exact version and files used |
| **Entropy**: what randomness is available on Windows 95/98/ME (OS APIs, which may be missing on the original Windows 95; timers; input timing), and how is it seeded and tested? | review of the APIs per OS version; statistical sanity checks; a design for seeding from several sources |
| **Key storage**: file format, transfer, wrapping options | prototype and review |
| **Memory footprint**: code size, RAM per connection | measured on the client builds |
| **Performance**: handshake time and throughput on a 486 DX2, a Pentium and a Pentium III, for each mode (TLS `psk_ke` and `psk_dhe_ke`; Noise with a PSK) | benchmarks in a VM and on real hardware, recorded in `BENCHMARKS.md` |
| **Server side**: interoperable Python support for the chosen protocol | for TLS, Python's standard `ssl` module first; for Noise, a surveyed library |

A custom cryptographic construction is not an option.

**Engineering targets** (D-051), not protocol limits. The client runs in a memory budget
of 1–32 MiB depending on the machine (`ARCHITECTURE.md` §2.5):

| Measure | Target |
|---|---|
| Extra RAM in steady state | ≤ 128 KiB |
| Peak extra RAM during the handshake | ≤ 256 KiB |
| Handshake latency on a 486 | preferably < 2 s |
| Transport buffers | configurable size; no duplicate copies of records; no reliance on swapping |

The CPU baseline is a 486DX-class processor, with no cryptographic instructions. Connections are
persistent, so a slow handshake costs less than steady-state memory.

**Measured separately**, for each shortlisted implementation and mode (TLS `psk_ke` and
`psk_dhe_ke`; Noise with a PSK), on each CPU class: executable
size; heap and stack use; peak handshake memory; steady-state memory; encryption and
decryption throughput; CPU utilization and cycles per byte; handshake latency.

**Server side.** Python 3.13 added TLS-PSK callbacks to `ssl.SSLContext`. Whether they
support TLS 1.3 external PSKs with the required mode, cipher suite and no session
tickets, or only TLS 1.2 PSK suites, depends on the OpenSSL build and is verified in the
evaluation, not assumed.

The outcome is recorded in `DECISIONS.md`, and `PROTOCOL.md` then names the channel
profile in §6.1.

## 7. Downloaded files

The protocol lets the server pass files to the client (PROTOCOL.md §10.8, D-081, D-087).
The secure channel protects a file in transit and nothing more:
- **The server does not inspect downloaded content.** It obtains the file with the
  user's browser session and passes the bytes on unchanged: no scanning, filtering or
  conversion. A downloaded file is as trustworthy as the web site it came from.
- The suggested file name comes from the web site and the server, and is untrusted. The
  client never uses it as a path; it only proposes a cleaned-up name in the save dialog.
- Nothing is saved without the user: every offer asks for a destination, and the client
  never opens or executes a downloaded file.
