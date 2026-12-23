# Splitweb 0.5-B (protocol 0.5): release notes

Release tag `0.5-B`. A security maintenance release of the **server**. The client, the protocol and
all server functions are those of 0.5-A; its notes, [`RELEASE-NOTES-0.5-A.md`](RELEASE-NOTES-0.5-A.md),
still describe requirements, licences, tested configurations and limitations, with one correction: the
server needs Python 3.12 or later, not 3.11, because the pinned NumPy does. Only 3.14 has been tested.

**In short:** three defects of Splitweb's own network guard are corrected (section 1). The Chromium build that the server
runs is the same as in 0.5-A and **still lacks many of Chromium's security fixes** (section 3).

## 1. Corrected: the network guard

The server's network guard is there so that a web page cannot reach the server's own computer or the private network
around it. In 0.5-A a page could get past it in three ways:

| Defect in the server of 0.5-A | Who is affected |
|---|---|
| WebRTC could send UDP packets around the guard, to any address the server's computer reaches | servers started with the optional `--browser headed` |
| The guard accepted a public address that belongs to the server's own computer, or to a device in the same network | servers with a public IPv4 address or global IPv6, both backends |
| The guard accepted IPv6 addresses that can lead to a private network, such as NAT64 addresses that carry a private IPv4 address | both backends, only in networks that forward such addresses |

Affected are the server of release 0.5-A and server source taken from the `main` branch before commit `ea99016` (23 December 2026).
Details: D-236 and D-240 in [`DECISIONS.md`](DECISIONS.md).

## 2. How to update

1. Stop the server.
2. Get the source of tag `0.5-B`: `git fetch --tags && git checkout 0.5-B` in an existing clone, or
   the source archive of the release page.
3. Start the server as before. The Python packages and the browser are the same, so nothing else has to be installed.

The Windows client needs no update. If the server cannot be updated yet, start it without
`--browser headed`; that avoids the first defect, not the others.

One change can be noticed: sites hosted on the server's own computer, or in the network it is attached to, are now
refused under their public address too. The error document calls them "not a public internet destination".

## 3. Not corrected

Two kinds of limitation remain. They are not among the defects of section 1, and this release does not change them.

**What the guard cannot recognise.** Protect these with a firewall on the server's computer, and with passwords:
- the public address of your router, if it answers there from inside your network;
- other networks of yours behind a router that use public addresses, and networks behind a VPN that do;
- the public address of the computer around it, if the server runs in a container or a virtual machine;
- a NAT64 prefix that your network has chosen for itself;
- some unusual network configurations, listed in D-240.

**Known defects of the pinned Chromium build.** 0.5-B still runs the Chromium build pinned by 0.5-A, 159.0.8154.6. That build does not update
itself. Of 525 Chromium security fixes announced for desktop up to 159.0.8154.112, the changes for 303 were found only in
later source, and some concern code that Splitweb's server does not use. No attack was tested. Chromium's sandbox stays on,
but **do not open sites you do not trust with this release**, on either backend. A server that uses the operating system's
own, maintained browser is in development.

## 4. The client package

| Item | Value |
|---|---|
| Package | `splitweb-0.5-A-win9x.zip`, 275,075 bytes, unchanged |
| SHA-256 of the package | `edf5ed156fe8630568177922cd3b663878efefd359d2bbbdde494b5da930f25b` |
| SHA-256 of `SPLITWEB.EXE` | `1fccf1327f74b617045eb03361bc955313196857005234023f19e5216e737068` |

It was neither rebuilt nor repackaged. Help, About and the package's files say 0.5-A.

## 5. Changes since 0.5-A

- `server/browsing/netguard.py`: the corrections; `server/tests/test_netguard.py`: their tests.
- Documentation: this file, the README's release section, the required Python version, links that named a tag that does not exist (`v0.5-A`),
  an appendix on Chromium's sandbox on Ubuntu, a note in `RUNNING.md` 5.9, `RELEASING.md`, D-236 and D-240.
- No change in `client-win32`, `libsplitweb`, `protocol`, `refclient`, `third_party` or `server/requirements.txt`.
