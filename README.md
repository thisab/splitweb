# Splitweb

**Browse the modern web from Windows 95/98/ME machines.**

Splitweb is a distributed web browser. A modern server runs Chromium: it handles TLS, JavaScript, CSS and layout. A small native client on the legacy machine receives a compact **display tree** (positioned text, boxes, images and interactive regions) and draws it with GDI. Text stays crisp, scrolling and text selection happen locally, and anything the client cannot draw is rasterized on the server and sent as a bitmap.

Unlike remote-framebuffer approaches (VNC, RDP, Browservice), Splitweb sends the *description* of the page, not its pixels. A 486 can draw text, rectangles and native controls perfectly well, so there is no reason to send them as images.

> **Status:** early prototype (v0). The protocol and server are under active development; the Windows client is not usable yet.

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
- The protocol is documented in [`docs/PROTOCOL.md`](docs/PROTOCOL.md). Design decisions and their rationale are in [`docs/DECISIONS.md`](docs/DECISIONS.md).
- Web platform evolution (new TLS versions, JavaScript APIs, CSS features) is absorbed by the server. The client binary does not need to change.

## Repository layout

```
docs/            protocol spec, decision log, benchmarks
protocol/        binary test vectors and their expected decodings
server/          Python server (Playwright + Chromium over CDP)
refclient/       reference client in Python, protocol decoder and tests
client-win32/    native client for Windows 95+ (C, OpenWatcom v2)
tools/           auxiliary tools (synthetic workload server, etc.)
spikes/          throwaway experiments
```

## Trying it

The project is not usable end to end yet. What can be run today:

- **Extraction spike:** see [`spikes/README.md`](spikes/README.md).
- **Protocol test vectors:** `python3 refclient/tests/test_vectors.py -v`
- **Decode a captured stream:** `python3 refclient/decode.py FILE --direction s2c`

## Security notes

- The v0 protocol has **no encryption and no authentication**. Run the server on a trusted LAN only. By default it binds to `127.0.0.1`.
- The legacy machine never talks to the internet directly. All TLS happens on the server.
- Cookies and logins live in the server's browser profile. Treat the server as sensitive.

## Licensing

Splitweb is released under the [MIT License](LICENSE).

The project only uses open-source dependencies. Each dependency and its license is listed in [`THIRD_PARTY.md`](THIRD_PARTY.md).