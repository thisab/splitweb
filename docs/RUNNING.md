# Running Splitweb: servers, client settings and manual acceptance

How to start a server, point the Windows client at it, and check the client by hand,
starting from a machine where no Splitweb server is running. Addresses below are
documentation examples (`192.0.2.10` stands for the server machine's LAN address).

## 1. Which server

| | Synthetic test server | Browsing server (Chromium) |
|---|---|---|
| Status | **available** | **not implemented yet** (milestone 2, in progress; `docs/ROADMAP.md`) |
| What it serves | built-in test pages, workloads and downloads (`*.invalid` addresses); no internet access, no HTML, CSS or JavaScript | real websites, rendered by Chromium |
| Program | `tools/synthetic/server.py` | none yet: `server/` is empty |
| Dependencies | Python 3.11 or later, standard library only; run from a checkout of this repository (it imports `refclient/` and the workload generators) | Python, Playwright and Chromium (planned) |
| Transport | development plaintext, **not encrypted**, enabled with `--plaintext` | the same, until the secure transport exists (milestone 2.6) |
| Default address and port | `127.0.0.1:8091` | planned: the same defaults |
| Used for | milestone 2.5c development, automated tests and its manual acceptance | browsing real sites, from milestone 2 on |

There is no command that browses real websites in this version. The scripts in `spikes/`
(for example `spikes/extract.py`) are offline experiments that write files: they are not
servers and the client cannot connect to them.

Port 8091 is the development plaintext transport's default; 8090 is reserved for the
secure transport, which does not exist yet. Either side can use another port, and
**the client's port must be the server's**. The Splitweb port has nothing to do with the
ports of the websites the server visits.

## 2. Starting the synthetic test server

From the repository's root directory:

```
python3 tools/synthetic/server.py --plaintext
```

It prints `splitweb synthetic server, development plaintext channel (not encrypted),
listening on 127.0.0.1:8091`, then a line per connection and request. Stop it with
Ctrl+C.

`127.0.0.1` is reachable from the same machine only. For a client on another machine
(the Windows 9x machine), give the server machine's own LAN address:

```
python3 tools/synthetic/server.py --plaintext --host 192.0.2.10
```

On Linux, `ip -4 addr` shows the machine's addresses. Use an isolated network only:
nothing is encrypted or authenticated. If a firewall blocks the port, allow TCP 8091 from
the client machine's address only. To check that it listens: `ss -ltn | grep 8091`.

Useful options (`--help` lists them all; the server's docstring lists every page):

| Option | Effect |
|---|---|
| `--port N` | another port; several servers can run on different ports |
| `--minor 0` | act as a protocol 1.0 server (no Forward, Reload, Stop, downloads) |
| `--max-sessions 0` | refuse every session (the client shows "the server is busy") |
| `--write-chunk N --write-delay MS` | send in small pieces, as over a slow link |
| `--ping-interval S` | keepalive interval (default 30 s) |
| `--offer-timeout S` | unanswered download offers expire (default 300 s) |

A quick check from the same machine, without the Windows client:

```
python3 tools/synthetic/check.py go:scene.invalid/page dl:http://download.invalid/size/100000
```

It ends with `0 problems` when the server works.

## 3. Client settings (`SPLITWEB.INI`)

The client reads `SPLITWEB.INI` next to `SPLITWEB.EXE` (or the file given with `-i`).
**Settings, Connection...** in the client's menu edits the same keys, checks them and
applies them without restarting (`docs/clients/win32.md`, "Network mode").

**For the synthetic server** (network mode):

```ini
[network]
transport=plaintext
server=192.0.2.10
port=8091
home=scene.invalid/page
```

`server` is the server machine's address as given to `--host` (or a host name that
resolves to it), `port` its `--port`. `home` is optional: the page requested at start.

**Without a server** (local fixture mode): no `[network]` section, or `transport=none`;
addresses are looked up in `[fixtures]`, which `make fixtures` writes together with the
fixture files (`client-win32/build/fix/`).

**For the browsing server**, when it exists: the same `[network]` keys, with its address
and port.

The download window's preference is kept as `autoclose` in `[downloads]`; it needs no
setting.

## 4. Manual acceptance of the Win32 client (milestone 2.5c)

Against the synthetic server; nothing here needs the internet.

**Prepare.**

1. On the server machine, check that nothing listens on the port: `ss -ltn | grep 8091`
   prints nothing. If a server is running, stop it (Ctrl+C in its terminal).
2. Start the server with the server machine's LAN address:
   `python3 tools/synthetic/server.py --plaintext --host 192.0.2.10`.
3. Build the client (`client-win32/`, `make`, OpenWatcom v2; see its Makefile), or take a
   prepared package. Copy `SPLITWEB.EXE` and a `SPLITWEB.INI` with the `[network]`
   section above to a **local** directory of the Windows machine (not a network drive).
4. Start `SPLITWEB.EXE`. The status strip says it connects to `192.0.2.10:8091` over
   development plaintext (not encrypted), then shows the home page.

**Check** (type the addresses in the address bar; the server adds `http://`):

| Area | Do | Expect |
|---|---|---|
| Rendering | `scene.invalid/page`, `scene.invalid/text`, `scene.invalid/images-pal8`, `scene.invalid/layers`, `scene.invalid/tall` | each scene drawn; scrolling with the keyboard, wheel and scrollbars; fixed and sticky layers stay in place |
| Workloads and links | `workload.invalid/wikipedia`, `hn`, `github`, `g1`, `discourse`; links on `scene.invalid/page` | large synthetic pages drawn and scrolled; over a link the status strip shows it (the cursor stays an arrow), and a click follows it |
| Navigation | Back, Forward, Reload; `test.invalid/slow` then Stop | Forward and Reload enabled after a page arrives; Stop abandons the 5 s load and keeps the shown page |
| Downloads | `download.invalid/size/3000000` | Save dialog; the progress window with bytes, percentage, rate and time left; the browser usable meanwhile; "Download complete" |
| | `download.invalid/unknown/3000000` | no percentage and no time left; the bytes and rate only |
| | `download.invalid/size/30000000`, then Cancel in the window | "Download cancelled", no file left |
| | the same, then the window's close box | a question; No keeps the download running |
| | `download.invalid/fail/3000` | "Download failed", the 3 000 bytes kept in `NAME.part` |
| | `download.invalid/expire`, leave the Save dialog open for 3 s | the offer is withdrawn |
| Connection | Settings, Connection: port 8092, OK | "Cannot connect … nothing accepts connections there", with the advice to check the server |
| | Settings, Connection: port 8091 again | the page is requested again and shown |
| | stop the server (Ctrl+C), then navigate | the connection is reported lost or refused; the last page stays shown |
| | start the server again, navigate | a new session; the page is shown |
| Fixture mode | Settings, Connection: None, OK | no connection; local fixture mode |

**Finish.** Close the client and stop the server with Ctrl+C. Record what differed from
the expectations.

The same checks run unattended through the client's test mode (`client-win32/tests/
gen_net.py` scripts N1, NC, ND, NK, NP and others, described there).
