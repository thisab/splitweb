# Transport security

This document plans how Splitweb connections are protected. `PROTOCOL.md` §6.1 defines the
boundary between the application protocol and the secure transport. Decisions are recorded
in `DECISIONS.md` (D-040 to D-043). **Nothing here is implemented.** The cryptographic
library and the final channel profile are chosen in the security evaluation milestone
(`ROADMAP.md`). Until then, every build speaks the development plaintext transport only
(§5) and must not be used outside an isolated test network.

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

## 2. Requirements

1. **Authenticated encryption** of all application traffic in both directions, from the
   first byte of the preamble on.
2. **Mutual authentication**: the server only serves clients holding a valid key; the
   client only talks to a server holding its key.
3. **Pre-shared keys**: each client has its own key, randomly generated with at least 256
   bits of entropy. Keys are independent of each other and can be revoked one at a time.
   No passwords, certificates or public-key infrastructure are required.
4. **Suitable for 486-class hardware**: the handshake and the bulk cipher must run in
   acceptable time on a 486 without an FPU, and fit in its memory.
5. **No dependency on the operating system's TLS** (Schannel on Windows, and its
   equivalents): legacy systems have obsolete or no TLS. The cryptographic code ships with
   the client.
6. **No downgrade**: no automatic fallback to plaintext, no negotiation of weaker
   modes, no 0-RTT data.
7. **Authenticated data only**: no application byte reaches the protocol decoder
   (libsplitweb) before the channel has authenticated it. The handshake must be complete
   with mutual authentication first.

## 3. First candidate: TLS 1.3 with a PSK and ChaCha20-Poly1305

To be evaluated first, before any alternative. Two key exchange modes are evaluated side
by side: `psk_ke` (below) and `psk_dhe_ke`, which adds an X25519 exchange. **Forward
secrecy is preferred**: `psk_dhe_ke` is chosen if its memory and handshake cost meet the
targets of §6 (D-051).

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

**Why TLS first.** It is a widely reviewed protocol with test suites and independent
implementations. Its PSK-only subset is small, and a standard protocol allows the server
side to use a mature library. A custom channel would need its own design review, which
this project cannot provide.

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

## 5. Development plaintext transport

- Permitted only for **explicit, isolated development testing**: emulators with
  user-mode networking, a test VLAN, loopback.
- It must be **enabled explicitly at both ends**:
  - on the server, by a command-line option that names the risk; it is not available
    from a configuration file default;
  - on the client, by a build option plus a configuration setting.

  Neither side ever falls back to it automatically. A secure client never connects to a
  plaintext server, and the reverse.
- A server in plaintext mode binds to loopback unless an address is given explicitly, logs
  a warning at start and on every connection, and does not load a user browser profile
  with real accounts (a fresh profile per session).
- Milestone 2.5 uses this mode only, inside the emulator's private network.

## 6. Security evaluation milestone

A dedicated milestone (`ROADMAP.md`) decides the production transport before any client
is used outside a test network. It answers:

| Question | Method |
|---|---|
| **Library**: which implementation provides TLS 1.3 PSK-only with ChaCha20-Poly1305, in C that builds for 32-bit Windows 9x (and later 16-bit targets) with OpenWatcom? | survey of candidates; build each one; record its language level, dependencies and configuration footprint |
| **Licensing**: is the library under a license accepted by `THIRD_PARTY.md`, and may it be redistributed in the client binary? | license review per D-025 and D-037. Copyleft (GPL, LGPL) is excluded |
| **Entropy**: what randomness is available on Windows 95/98/ME (OS APIs, which may be missing on the original Windows 95; timers; input timing), and how is it seeded and tested? | review of the APIs per OS version; statistical sanity checks; a design for seeding from several sources |
| **Key storage**: file format, transfer, wrapping options | prototype and review |
| **Memory footprint**: code size, RAM per connection | measured on the client builds |
| **Performance**: handshake time and throughput on a 486 DX2, a Pentium and a Pentium III, with `psk_ke` and `psk_dhe_ke` | benchmarks in a VM and on real hardware, recorded in `BENCHMARKS.md` |
| **Server side**: a library for the Python server that supports external PSK in TLS 1.3 | survey; Python's standard `ssl` module is checked for TLS 1.3 external-PSK support first |
| **Alternatives**, only if TLS 1.3 PSK-only fails the above | a Noise protocol pattern with a pre-shared key, or another reviewed design. A custom construction is the last resort and needs external review |

**Engineering targets** (D-051), not protocol limits. The client runs in a memory budget
of 1–32 MiB depending on the machine (`ARCHITECTURE.md` §2.5):

| Measure | Target |
|---|---|
| Extra RAM in steady state | ≤ 128 KiB |
| Peak extra RAM during the handshake | ≤ 256 KiB |
| Handshake latency on a 486 | preferably < 2 s |
| Transport buffers | configurable size; no duplicate copies of records; no reliance on swapping |

The CPU baseline has no FPU and no cryptographic instructions. Connections are
persistent, so a slow handshake costs less than steady-state memory.

**Measured separately**, for `psk_ke` and `psk_dhe_ke`, on each CPU class: executable
size; heap and stack use; peak handshake memory; steady-state memory; encryption and
decryption throughput; CPU utilization and cycles per byte; handshake latency.

**Server side.** Python 3.13 added TLS-PSK callbacks to `ssl.SSLContext`. Whether they
support TLS 1.3 external PSKs with the required mode, cipher suite and no session
tickets, or only TLS 1.2 PSK suites, depends on the OpenSSL build and is verified in the
evaluation, not assumed.

The outcome is recorded in `DECISIONS.md`, and `PROTOCOL.md` then names the channel
profile in §6.1.
