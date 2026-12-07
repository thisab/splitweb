# Splitweb

**Browse the modern web from Windows 95/98/ME machines.**

Splitweb is a distributed web browser. A modern server runs Chromium: it handles TLS, JavaScript, CSS and layout. A small native client on the legacy machine receives a compact **display tree** (positioned text, boxes, images and interactive regions) and draws it with GDI. Text stays crisp, scrolling and text selection happen locally, and anything the client cannot draw is rasterized on the server and sent as a bitmap.

Unlike remote-framebuffer approaches (VNC, RDP, Browservice), Splitweb sends the *description* of the page, not its pixels. A 486 can draw text, rectangles and native controls perfectly well, so there is no reason to send them as images.

> **Status:** early prototype. Protocol 1.1 is specified and has a reference decoder with conformance vectors. The Windows client works against a synthetic development server that serves test pages; the Chromium server, which browses real websites, is not usable yet.

## How it works

```
        Internet (HTTPS, TLS 1.3, modern JS/CSS)
                         │
┌────────────────────────┴────────────────────────┐
│ Splitweb server (modern Linux machine)          │
│  Chromium (unmodified, driven over CDP)         │
│  Display-tree extractor  ·  image transcoder    │
│  Session manager  ·  bitmap fallback            │
└────────────────────────┬────────────────────────┘
                         │  Splitweb protocol
                         │  (binary, one TCP connection, LAN only)
┌────────────────────────┴────────────────────────┐
│ Splitweb client (Windows 95/98/ME)              │
│  Retained display tree  ·  GDI renderer         │
│  Local scrolling  ·  native Win32 controls      │
│  Winsock 1.1  ·  no external DLLs               │
└─────────────────────────────────────────────────┘
```

- The **server is the authoritative source** of page state. The client holds a derived representation, optimized for display and interaction.
- Native clients share a portable protocol library and a secure transport layer; only the platform backend differs ([`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)). The plan is in [`docs/ROADMAP.md`](docs/ROADMAP.md).
- The protocol is platform-neutral and documented in [`docs/PROTOCOL.md`](docs/PROTOCOL.md). How to write a client for a new platform: [`docs/IMPLEMENTING_A_CLIENT.md`](docs/IMPLEMENTING_A_CLIENT.md); platform profiles are in [`docs/clients/`](docs/clients/). Design decisions and their rationale are in [`docs/DECISIONS.md`](docs/DECISIONS.md).
- Web platform evolution (new TLS versions, JavaScript APIs, CSS features) is absorbed by the server. The client binary does not need to change.

## Repository layout

```
docs/            protocol spec, decision log, benchmarks
protocol/        binary test vectors and their expected decodings
server/          Python server (Playwright + Chromium over CDP)
refclient/       reference client in Python, protocol decoder and tests
libsplitweb/     portable C89 protocol library for native clients
client-win32/    native client for Windows 95+ (C, OpenWatcom v2)
tools/           auxiliary tools (synthetic workload server, etc.)
spikes/          throwaway experiments
```

## Trying it

The project is not usable end to end yet. What can be run today:

- **Extraction spike:** see [`spikes/README.md`](spikes/README.md).
- **Protocol tests and conformance vectors:** `python3 -m unittest discover -s refclient/tests -v`
- **Decode a vector:** `python3 refclient/decode.py protocol/vectors/07_document.vec`
- **Decode a captured stream:** `python3 refclient/decode.py FILE --direction s2c` (see `--help` for session parameters)
- **Synthetic server:** `python3 tools/synthetic/server.py --plaintext` (test pages only; options in its `--help` and docstring).
- **Browsing server:** `.venv/bin/python server/browse.py --plaintext` after the installation in [`docs/RUNNING.md`](docs/RUNNING.md) section 5; check the Chromium sandbox with `.venv/bin/python server/check_sandbox.py`; tests: `cd server && ../.venv/bin/python -m unittest discover -s tests -t .`.
- **Windows client:** `make` in `client-win32/` with OpenWatcom v2 (see the Makefile); connecting it is described below and in [`docs/clients/win32.md`](docs/clients/win32.md).

## Connecting a client to a server

**Start here:** [`docs/RUNNING.md`](docs/RUNNING.md) has the commands to start a server,
the client settings for each server, and a manual test procedure. Two servers exist: the
synthetic test server (built-in test pages) and the browsing server, which renders real
websites with Chromium (milestone 2 phase 1: typed addresses and resizing). The browsing
server's installation, including the one-time Chromium sandbox prerequisite on Ubuntu
(an AppArmor profile), its startup and troubleshooting are in
[`docs/RUNNING.md`](docs/RUNNING.md), section 5.

The client connects to a **Splitweb server**, not to websites: websites are typed in the
client's address bar, and the server fetches them over their usual HTTP and HTTPS ports.
The Splitweb port is the server's own.

| Transport | Default TCP port | Status |
|---|---|---|
| Secure channel (mutual authentication, per-client keys) | 8090 | reserved; not implemented yet |
| Development plaintext (**not encrypted**, isolated networks only) | 8091 | implemented; must be enabled explicitly at both ends |

- **Server:** both servers (`tools/synthetic/server.py --plaintext`, `server/browse.py
  --plaintext`) listen on `127.0.0.1:8091` by default, so only clients on the same machine can reach them. For a
  client on another machine, give an address of the server that the client can reach with
  `--host` (for example `--host 192.0.2.10`), and another port with `--port` if needed.
  Several servers can run side by side on different ports.
- **Client:** the Windows client takes the server's address and port from `[network]` in
  `SPLITWEB.INI`, or from its **Settings, Connection** dialog, which saves them there and
  applies them without restarting. The client's port must match the server's.
- Details: ports and the channel in [`docs/PROTOCOL.md`](docs/PROTOCOL.md) §6.1, the
  client's settings and its connection errors in
  [`docs/clients/win32.md`](docs/clients/win32.md#network-mode), and the security model
  in [`docs/SECURITY.md`](docs/SECURITY.md).

## Security notes

- Production connections will use an authenticated, encrypted channel with a separate, revocable pre-shared key per client (planned in [`docs/SECURITY.md`](docs/SECURITY.md); not implemented yet).
- Until then only a **development plaintext** channel exists, with **no encryption and no authentication**. Use it only on an isolated test network, never with a browser profile holding real accounts. By default the server binds to `127.0.0.1`.
- The legacy machine never talks to the internet directly. All TLS happens on the server.
- Cookies and logins live in the server's browser profile. Treat the server as sensitive.

## Licensing

Splitweb is released under the [MIT License](LICENSE).

The project only uses open-source dependencies. Each dependency and its license is listed in [`THIRD_PARTY.md`](THIRD_PARTY.md).