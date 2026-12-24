# Running Splitweb: servers, client settings and manual acceptance

How to start a server, point the Windows client at it, and check the client by hand,
starting from a machine where no Splitweb server is running. Addresses below are
documentation examples (`192.0.2.10` stands for the server machine's LAN address).

## 1. Which server

| | Synthetic test server | Browsing server (Chromium) |
|---|---|---|
| Status | **available** | **available, milestone 2 phase 1**: typed addresses and resizing (section 5) |
| What it serves | built-in test pages, workloads and downloads (`*.invalid` addresses); no internet access, no HTML, CSS or JavaScript | real websites over HTTP and HTTPS, rendered by Chromium |
| Program | `tools/synthetic/server.py` | `server/browse.py` |
| Dependencies | Python 3.11 or later, standard library only; run from a checkout of this repository (it imports `refclient/` and the workload generators) | Python 3.12 or later (required by the pinned NumPy; only 3.14 has been tested), the packages of `server/requirements.txt`, Playwright's Chromium headless shell, the Liberation fonts; on some Linux distributions a one-time AppArmor profile (section 5.2) |
| Transport | plaintext TCP, **not encrypted or authenticated**, for a trusted network isolated by its operator; enabled with `--plaintext` | the same |
| Default address and port | `127.0.0.1:8091` | `127.0.0.1:8091` |
| Used for | milestone 2.5c development, automated tests and its manual acceptance | browsing real sites, from milestone 2 on |

Both servers share the protocol and session code (`server/swcore/`) and accept the same
common options. Run one of them per port. The scripts in `spikes/` (for example
`spikes/extract.py`) are offline experiments, not servers;
those that opened websites are disabled (D-235).

Port 8091 is the plaintext transport's default; 8090 is reserved for a possible later
secure channel, which is not defined in this version (D-142). The servers' start-up lines
still say "development plaintext channel (not encrypted)"; the wording is historical. Either side can use another port, and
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

On Linux, `ip -4 addr` shows the machine's addresses. Use a trusted network isolated by
its operator only: nothing is encrypted or authenticated, and there is no integrity beyond TCP
checksums. If a firewall blocks the port, allow TCP 8091 from
the client machine's address only. To check that it listens: `ss -ltn | grep 8091`.

Useful options (`--help` lists them all; the server's docstring lists every page):

| Option | Effect |
|---|---|
| `--port N` | another port; several servers can run on different ports |
| `--max-sessions 0` | refuse every session (the client shows "the server is busy") |
| `--write-chunk N --write-delay MS` | send in small pieces, as over a slow link |

| `--ping-interval S` | keepalive interval (default 30 s) |
| `--image-resize MODE` | adaptive image resolution (D6.2): `auto` (default: `balanced` for `RGB565` sessions, `availability` for `PAL8`/`RGB555`/`RGB888`; pass `balanced` explicitly when the `PAL8` clients are known to render indexed colour efficiently, i.e. 8 bpp displays), `off`, `availability` (reduce photographs only so that they can be shown), `balanced` (also bound decode and paint work: ≤ 250 000 px per image, ≤ 500 000 per screen), `speed` (100 000 / 250 000). Needs `IMAGE_STRETCH`; text, UI, line art and small images are never reduced |
| `--offer-timeout S` | unanswered download offers expire (default 300 s) |

The protocol is experimental (current version 0.5, spoken by every component in this tree; D-114 to D-116, D-194): the client, the synthetic server and
the browsing server must be built from the same commit's protocol version. A client of
another version is refused, and its status strip names both versions; the manual
packages must be rebuilt whenever the protocol changes.

Since D9 the synthetic and browsing servers and the Win32 client (version 0.5-A) speak
protocol 0.5. A client built from the current tree speaks the same protocol as both servers. On the host, the network scripts are checked against
the synthetic server; on hardware the 0.4 client has run against the synthetic server only (one
Pentium MMX 233, 2026-12-11). Local fixture mode also works.

The prepared manual package (`client-win32/build/manual-net`) is the physically validated
0.3-B package (client 0.3-B, SHA-256 prefix `e2203550`, protocol 0.3). It is **not**
compatible with the current servers: 0.3 and 0.4 peers refuse each other at the preamble. It
works only with a server checked out from a commit before the 0.4 wire switch (the last such
commit is `2c36b59`, 2026-12-10). It is a manual test package, not a release; it is not
replaced, and there is no 0.4 package.

To see that refusal, `tools/synthetic/other_version.py` runs the same synthetic server
as another 0.x version; it refuses every client of the current version:

```
python3 tools/synthetic/other_version.py 0.5 --plaintext --host 192.0.2.10 --port 8093
```

The client then shows "incompatible protocol: the server does not support version 0.4.
It says: client 0.4 not supported; server speaks 0.5" (the wording of the reason is the
server's; the version numbers follow the current client). A server built before the 0.1
migration (protocol 1.x) closes the connection without the reason; the client then
reports only that the server closed the connection.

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
`scene.invalid/page` is a synthetic-server fixture for testing only; a public package leaves `home` empty.

**Without a server** (local fixture mode): no `[network]` section, or `transport=none`;
addresses are looked up in `[fixtures]`, which `make fixtures` writes together with the
fixture files (`client-win32/build/fix/`). The network scripts that `make fixtures` used to
write now come from `make fixtures-net` (since C2g step g4; they need a 0.4 server).

**Image limits** (optional, `[images]`; IMAGES.md §4.6). The client computes the image
budget from the machine's physical memory; each key can only lower the computed value (a
larger value is ignored and logged):

```ini
[images]
ImageBudgetKiB=4096
DecodeReserveKiB=1024
MaxEncodedKiB=512
MaxDecodedKiB=2048
Codecs=deflate,jpeg
```

- `ImageBudgetKiB`: upper bound of the image budget A.
- `DecodeReserveKiB`: upper bound of the decode reserve R.
- `MaxEncodedKiB`: upper bound of the largest encoded image accepted.
- `MaxDecodedKiB`: upper bound of the largest decoded image accepted.
- `Codecs`: the codecs offered, a list of `deflate` and/or `jpeg`; an empty value offers
  none (RAW images only, no decoder workspace).
- `JpegIdct` (optional, default `accurate`): JPEG integer IDCT method: `accurate` (`islow`,
  default) or `fast` (`ifast`, opt-in). Invalid values fall back to `accurate` and log a warning.
- `JpegUpsampling` (optional, default `merged`): JPEG chroma upsampling: `merged` (`no-fancy`,
  `0`, default — D5 setting `s2`) or `fancy` (`1`). Invalid values fall back to `merged` and log
  a warning.
- `JpegMmx` (optional, default `auto`): in `JPEG=turbo-mmx` builds, `auto` (`1`, `yes`, `on`,
  default) enables run-time MMX when the CPU supports it, and `0` (`off`, `no`, `scalar`) forces
  the scalar fallback. Invalid values fall back to `auto` and log a warning.

When A is 0 (very little memory) the status strip adds "Insufficient memory for images." and
every image is shown as a placeholder.

**For the browsing server**: the same `[network]` keys, with its address and port. `home`
may be a website address, for example `home=news.ycombinator.com`.

The download window's preference is kept as `autoclose` in `[downloads]`; it needs no
setting.

## 4. Manual acceptance of the Win32 client (milestone 2.5c)

Against the synthetic server; nothing here needs the internet. This procedure needs a client
and a server of the same protocol version: a client built from the current tree with the
current synthetic server (protocol 0.4). The 0.3-B package (step 3) works only with a server
from before the 0.4 wire switch (see section 2). This manual procedure has not been repeated on hardware with
protocol 0.4; the 0.4 hardware runs of 2026-12-11 were scripted and covered the image paths (see
`docs/c2/C2G-SERVER-MIGRATION.md` §15 to §17).

**Prepare.**

1. On the server machine, check that nothing listens on the port: `ss -ltn | grep 8091`
   prints nothing. If a server is running, stop it (Ctrl+C in its terminal).
2. Start the server with the server machine's LAN address:
   `python3 tools/synthetic/server.py --plaintext --host 192.0.2.10`.
3. Build the client (`client-win32/`, `make`, OpenWatcom v2; see its Makefile), or take a
   prepared package (the 0.3-B package; it needs a server from before the 0.4 wire switch and
   is refused by the current servers, see section 2). Copy `SPLITWEB.EXE` and a `SPLITWEB.INI` with the `[network]`
   section above to a **local** directory of the Windows machine (not a network drive).
4. Start `SPLITWEB.EXE`. The status strip says it connects to `192.0.2.10:8091` over
   development plaintext (not encrypted), then shows the home page.

**Check** (type the addresses in the address bar; the server adds `http://`):

| Area | Do | Expect |
|---|---|---|
| Rendering | `scene.invalid/page`, `scene.invalid/text`, `scene.invalid/images-pal8`, `scene.invalid/layers`, `scene.invalid/tall` | each scene drawn; scrolling with the keyboard, wheel and scrollbars; fixed and sticky layers stay in place |
| Workloads and links | `workload.invalid/wikipedia`, `hn`, `github`, `g1`, `discourse`; links on `scene.invalid/page` | large synthetic pages drawn and scrolled; over a link the status strip shows it (the cursor stays an arrow), and a click follows it |
| Fragments | `scene.invalid/sections#s3`; the section links at its top; `#missing`; `#end`; Back and Forward | the page opens at section 3; a section link scrolls without a new page and the address bar shows its fragment; `#missing` stays in place with the new address; `#end` stops at the bottom; Back and Forward move between the fragments |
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
| Version refusal | Settings, Connection: port 8093, with `other_version.py 0.5` running there (section 2), OK | "incompatible protocol … server speaks 0.5"; no session; the shown page stays |
| | Settings, Connection: port 8091 again | a new session; the page is shown |
| Fixture mode | Settings, Connection: None, OK | no connection; local fixture mode |

**Finish.** Close the client and stop the server with Ctrl+C. Record what differed from
the expectations.

The same checks run unattended through the client's test mode (`client-win32/tests/
gen_net.py` scripts N1, NC, ND, NK, NP and others, described there).

## 5. The browsing server

`server/browse.py` loads the address typed in the client in Chromium on the server
machine, converts the page to the protocol's display objects and sends them to the
client. It is meant for a trusted network isolated by its operator: nothing is encrypted or
authenticated, and there is no integrity beyond TCP checksums (`PROTOCOL.md` §6.1, D-142).
Never expose it to the internet or any untrusted network, and avoid accounts, passwords and
other sensitive data.

**Two browser sources (D-235).** Without `--browser-config` the server runs Playwright's pinned
test build, which opens only the local test pages named with `--allow-test-origin`; every other
address is refused. Browsing websites needs the *system source*: a Chromium that the operating
system installs and updates (5.10). Sections 5.1 to 5.9 describe what both share and the pinned
build's own setup.

The steps are kept apart: 5.1 is done once per checkout, 5.2 once per machine by its
administrator (and again after some upgrades), 5.3 and 5.4 every time, without
administrator rights.

Paths below are examples: `<repo>` is the checkout of this repository, `<user>` the
account that runs the server, and `<cache>` Playwright's browser directory (by default
`/home/<user>/.cache/ms-playwright` on Linux).

### 5.1 Dependencies (once per checkout)

On the server machine (Linux; the instructions are tested on Ubuntu):

```
cd <repo>
python3 -m venv .venv
.venv/bin/pip install -r server/requirements.txt
.venv/bin/python -m playwright install chromium-headless-shell
```

The Liberation fonts must be installed system-wide (Debian and Ubuntu package
`fonts-liberation`; `fc-list | grep -c Liberation` shows them). Chromium draws pages with
them, and the server reads their character widths (D-091). The packages and their licenses
are listed in `THIRD_PARTY.md`.

`playwright install` prints where it put Chromium, under `<cache>`, for example
`<cache>/chromium_headless_shell-1260/chrome-headless-shell-linux64/chrome-headless-shell`.
The number changes with Playwright versions.

**A separate development environment.** Another version of Playwright, for example to test the development version next to an installed release, gets its own virtual environment
and its own directory for browsers. The release's `.venv` and `<cache>` stay as they are:

```
cd <repo>
python3 -m venv .venv-1.66.1
.venv-1.66.1/bin/pip install -r server/requirements.txt
export PLAYWRIGHT_BROWSERS_PATH=$PWD/.browsers-1.66.1
.venv-1.66.1/bin/python -m playwright install chromium-headless-shell chromium
cd server && ../.venv-1.66.1/bin/python -m unittest discover -s tests -t .
```

Both directories are ignored by git. The variable is for Playwright's own builds only: the system source (5.10) refuses it. Where AppArmor restricts user
namespaces, the two builds need profiles of their own (5.2, 5.9) with these paths; that concerns development and regression tests, not users of a system browser.

### 5.2 One-time operating system prerequisite: the Chromium sandbox

This is a step for Playwright's own builds, that is for releases 0.5-A and 0.5-B and for tests. With the system source (5.10), first choose a browser that needs no such step:
`server/check_browser.py --list` names them. Splitweb never does any of this by itself, and nothing here runs automatically.

**What the step changes:** it adds one file, `/etc/apparmor.d/splitweb-...`, that permits user namespaces to one program. **What the restriction protects:** programs that were
taken over find it harder to attack the kernel. **What the step costs:** that protection, for whatever is stored at that one path ("Security of a directory the user can write", below).
"Roll back" undoes it completely.

**If the kernel itself switches user namespaces off** (`kernel.unprivileged_userns_clone = 0` on some Debian-based systems, or `user.max_user_namespaces = 0`), there is no
exception for one program. Changing the setting gives every program access to them again; on a computer that somebody else administers, that is their decision. Splitweb does not
recommend it; run the server on another computer instead. To look, without administrator rights: `sysctl kernel.unprivileged_userns_clone user.max_user_namespaces`. An
administrator who decides to change it notes the old value first, tries `sudo sysctl -w <name>=<value>` (lasts until the next start of the computer), and undoes it with the same command and the old value.

The server always runs Chromium with its sandbox. It has no option to turn the sandbox off
and never falls back to `--no-sandbox`. On Linux the sandbox needs unprivileged user
namespaces.

**Who needs this step.** Ubuntu 23.10 and later restrict unprivileged user namespaces to
programs that an AppArmor profile allows. The stock profiles cover the Chrome and Chromium
packages of the distribution, not the copy Playwright downloads. Check:

```
cat /proc/sys/kernel/apparmor_restrict_unprivileged_userns
```

- `1`: this step is needed.
- `0`, or the file does not exist: skip this step. This is the case on Debian, Fedora and
  most other distributions, and on Ubuntu before 23.10. Run `server/check_sandbox.py`
  (below) anyway: it says whether the sandbox works.

Do not change that setting: the profile below allows exactly one program and leaves the
restriction on for everything else.

**Identify the executable and the AppArmor ABI.**

```
cd <repo>
.venv/bin/python -m playwright install --dry-run chromium-headless-shell
grep -h '^abi' /etc/apparmor.d/chrome /etc/apparmor.d/chromium 2>/dev/null | sort -u
```

The first command prints, under "Chrome Headless Shell", the `Install location` of the
version this Playwright uses, for example `<cache>/chromium_headless_shell-1260`. The
executable is `chrome-headless-shell-linux64/chrome-headless-shell` inside it; check that
it exists with `ls -l`. The second command shows the ABI line of the distribution's own
browser profiles (for example `abi <abi/5.0>,`); use the same line. Without those
profiles, `ls /etc/apparmor.d/abi/` lists the ABIs the system has: take the highest plain
number.

**The profile.** Write `/etc/apparmor.d/splitweb-chromium-headless-shell` (as root), with
the exact path of the executable, written out in full (no wildcards):

```
abi <abi/5.0>,
include <tunables/global>

profile splitweb-chromium-headless-shell /home/<user>/.cache/ms-playwright/chromium_headless_shell-NNNN/chrome-headless-shell-linux64/chrome-headless-shell flags=(unconfined) {
  userns,
  include if exists <local/splitweb-chromium-headless-shell>
}
```

It follows the distribution's own Chrome profile: the program stays unconfined (as any
program without a profile) and may create user namespaces, which is what its sandbox needs.

**Install and activate** (as root):

```
sudo apparmor_parser -r /etc/apparmor.d/splitweb-chromium-headless-shell
sudo aa-status | grep splitweb
```

The profile is loaded at once and again at every boot.

**Verify** (as the user who runs the server, from a normal terminal, without `sudo`):

```
cd <repo>
.venv/bin/python server/check_sandbox.py
```

Expected: the executable path, the browser process's AppArmor label
`splitweb-chromium-headless-shell (unconfined)`, each renderer with
`seccomp 2, no_new_privs 1 ... sandboxed`, and the last line `RESULT: sandbox enabled`
(exit status 0). The check launches Chromium as the server does, asks it for its processes
(`SystemInfo.getProcessInfo`) and inspects each renderer in `/proc`: a seccomp-BPF filter,
no_new_privs, and user and PID namespaces of its own. A value it cannot read counts as a
failure. The GPU and network processes are listed for information.

**Roll back** (as root):

```
sudo apparmor_parser -R /etc/apparmor.d/splitweb-chromium-headless-shell
sudo rm /etc/apparmor.d/splitweb-chromium-headless-shell
```

After this the browsing server refuses to start on such a system (5.5).

**Browser launch policy (D-216).** Both backends require the reviewed Playwright Python,
bundled driver and Chromium versions in `server/browsing/launch_policy.py`. Before accepting
navigation, the launcher checks the browser process's actual arguments, including the private
debugging pipe, proxy settings and feature lists. An unreadable or unexpected command line
stops that launch. Chromium's IPC flood protection, third-party storage partitioning and
HTTPS upgrade features keep their browser defaults. The two builds can differ in which
features they implement. All disable WebGL and OpenGL, including SwiftShader's; with SwiftShader,
Chromium 156 ran its GPU process without a sandbox (D-259). Sites requiring
3D graphics may show a fallback or a blank area. Canvas 2D and software compositing remain
available. WebGPU is a separate API. The local test reports whether it can obtain an adapter.

**Browser builds and security updates.** Playwright downloads Google's builds: the headless
shell (`chrome-headless-shell`) for the default backend and Chrome for Testing for the headed
backend (5.9). Neither updates itself. Chromium's security FAQ says of them
(https://chromium.googlesource.com/chromium/src/+/HEAD/docs/security/faq.md, "What is the threat
model for Chrome for Testing?", read on 2026-12-22):

> Chrome for Testing is a distribution of current and older versions of Chrome. It does not
> auto-update. Therefore, it may lack recent fixes for security bugs. Security bugs can more easily
> be exploited once their fixes are published in the main Chromium source code repository and so
> it is unsafe to use Chrome for Testing to access any untrusted website. You should use Chrome for
> Testing only for browser automation and testing purposes, consuming only trustworthy content.
> `chrome-headless-shell` also lacks auto-updates and so, for the same reason, should only be used
> to consume trusted content.

A browsing server loads whatever site its user asks for, so every site it visits counts as
untrusted in this sense, on both backends. **For this reason the pinned builds open local test pages
only (D-235), with no option to lift that; websites need the system source (5.10).** The same FAQ recommends tracking the latest stable
release ("the safest version of Chrome/Chromium is always the latest stable version"). The pinned
build, 161.0.8219.4, is fixed for each Playwright version; it receives security fixes only when
the operator upgrades Playwright and its pinned build, as below. Between upgrades it falls behind
Chrome's stable releases. The server's other protections (the sandbox, the network guard, the
launch policy, the memory limits, one session at a time, a fresh profile per session) reduce
the harm a compromised renderer can do; they do not replace security fixes. Upgrade
Playwright promptly all the same: its driver controls the system browser too. The Chrome for Testing archive also contains Google's non-free Widevine
module; licensing of both builds: `THIRD_PARTY.md`, "Browser builds".

**After a Playwright or Chromium upgrade.** Review the bundled driver's default switches,
including the full ordered `--disable-features` argument, before updating the policy and
dependency pins together. The browser distribution requires operator-managed security updates.
Run `python -m unittest tests.test_launch_policy tests.test_containment tests.test_netguard tests.test_qualify`
in `server/` in the virtual environment with `SPLITWEB_TEST_BROWSER=shell` and again with
`SPLITWEB_TEST_BROWSER=headed`. Verify sandboxing for each backend as described here and in 5.9.
A new Playwright version downloads Chromium
to a new directory (`chromium_headless_shell-NNNN` with another number). The profile names
the old path, so the new Chromium is not covered, and the server stops at startup with
"Chromium did not start with its sandbox". Find the new path (as above), change the path
in the profile, load it again with `apparmor_parser -r`, run `check_sandbox.py`, and
delete the old browser directory under `<cache>` once no other Playwright installation
on the machine uses it. Started from a desktop terminal that has an AppArmor label of its own, the new Chromium
may work without the changed profile, because it inherits that label. `check_sandbox.py` then reports the sandbox as enabled, but
`tests.test_qualify` fails with "the browser runs under the AppArmor label of the launching session": the
profile still has to be changed.

**Full Chromium build.** The profile covers the headless shell only. The full build
(`chromium-NNNN/chrome-linux64/chrome`), used by the opt-in headed backend (5.9), needs a
profile of its own, written in the same way (5.9).

**Security of a directory the user can write.** The profile allows user namespaces to
whatever file is at that path. Under the user's home directory, any program running as
that user can replace the file, and that program then gets the same permission. This
grants only what the restriction withholds (unprivileged user namespaces, which every
program had before Ubuntu 23.10); it does not give administrator rights. It is acceptable
on a single-user development machine. It is not acceptable on a shared or production
machine: there, use the deployment below.

**Production deployment.** Websites are browsed with the system source (5.10), whose browser the
operating system installs; the points below about Playwright's own browsers concern test hosts.

- A dedicated system account without a login shell (for example `splitweb`) runs the
  server. It holds no other data or credentials.
- Chromium is installed to a directory that only root can write, with the environment
  variable `PLAYWRIGHT_BROWSERS_PATH`, for example
  `sudo PLAYWRIGHT_BROWSERS_PATH=/opt/splitweb/browsers <repo>/.venv/bin/python -m playwright install chromium-headless-shell`,
  then `chown -R root:root /opt/splitweb` and no write permission for others. The
  checkout and its `.venv` are root-owned and read-only for the service account as well.
- The server runs with the same `PLAYWRIGHT_BROWSERS_PATH`, and the AppArmor profile
  names the executable under `/opt/splitweb/browsers`.
- The service manager starts it as the service account, bound to the LAN address only,
  with the firewall allowing the clients' addresses to the port.
- Even with the network guard (5.3), a firewall or network namespace that keeps the
  service account away from the LAN's other hosts is advisable.

### 5.3 Configuration

`.venv/bin/python server/browse.py --help` lists the options. Those of the synthetic
server (`--plaintext`, `--host`, `--port`, `--ping-interval`, `--max-sessions`,
`--write-chunk`, `--write-delay`) work the same way. Specific to it:

| Option | Effect |
|---|---|
| `--load-timeout S` | seconds to wait for a page's load event (default 30); what arrived by then is shown |
| `--page-deadline S` | seconds allowed for one request in all (default 60); a request that exceeds it is shown as the error document "The page took too long to process" (D-122) |
| `--late-recapture S` | with INTERACTION (protocol 0.5): a newly loaded page is checked again S seconds after its document (at most 5, default 2) and refreshed once if it changed (PROTOCOL.md 10.13); 0 disables it |
| `--frames off\|show` | frame content (`<iframe>`, `<frame>`): `off` (default) shows nothing; `show` sends each visible frame box as a non-interactive bitmap of Chromium's pixels, after the page's other images, at most 16 frames and 2 million pixels per page; refused ones are placeholders (D-212). With INTERACTION, links, buttons and checkboxes inside the frames shown are clickable, validated at every level of the frame (D-214, PROTOCOL.md §9.5.1); text fields inside frames are not. Experimental |
| `--allow-test-origin ADDRESS:PORT` | testing only: also allow this exact non-public address and port, for local test pages; repeatable. Never needed to browse websites. The pinned test build accepts loopback addresses only |
| `--browser-config FILE` | selects the operating system's own browser (5.10); without it the pinned test build runs and opens local test pages only |

**Network guard.** Each session's Chromium reaches the network only through the server's
own filtering proxy (D-092). Every request (the page, redirects, images, scripts, frames,
fetch, WebSocket) goes to a public internet address only: loopback, private, link-local,
shared, multicast and reserved addresses are refused, after resolving the name once and
connecting to the address that was checked. So are public addresses that belong to the server's
own computer or to a network that it is attached to without a router (D-240): a site of your own there does
not open. A refused page is shown as an error document
("refused: the address is not a public internet destination, or it is in the server's own network").
Not recognised, so protect them yourself: your router's own public address, the computer around a container or
virtual machine that runs the server, and other networks of yours or behind a VPN that use public addresses. HTTPS certificates are
verified by Chromium as usual. This is a strong measure, not proof of complete
protection: see D-092 for its limits.

**Each session** starts its own Chromium with a temporary profile (no cookies or history
are kept), at the client's viewport size, and closes it when the session ends.

### 5.4 Starting the server (no administrator rights)

From the repository's root directory, as the normal user:

```
.venv/bin/python server/browse.py --plaintext --host 192.0.2.10 --browser-config <file>
```

`<file>` selects the system browser (5.10). Without that option only local test pages can be opened.

It first checks its prerequisites (Liberation fonts installed, Chromium starting with its
sandbox, renderers sandboxed; about half a second), prints `splitweb browse: Chromium
sandbox verified (backend shell, startup ... ms)`, then `splitweb browsing server,
development plaintext channel (not encrypted), listening on 192.0.2.10:8091`. Without `--host` it listens on
`127.0.0.1` only. Stop it with Ctrl+C; each session's Chromium is closed with it.

The client's `SPLITWEB.INI` is that of section 3 with this server's address and port.
Type an address in the client: `news.ycombinator.com`, or
`en.wikipedia.org/wiki/Intel_80486`. An address without a scheme is tried with
`https://` first. SplitWeb may retry over plain HTTP only if the initial connection
was refused before TLS (D-217). Certificate errors, TLS failures and timeouts never
trigger this retry. Type `http://` explicitly for a known HTTP-only service, including
a local test origin serving plain HTTP on a custom port.

A quick check from the same machine, without the Windows client:

```
python3 tools/synthetic/check.py go:news.ycombinator.com resize:800x500
```

It ends with `0 problems`. The server's log has one line per page: load, capture and
conversion times, objects, characters replaced, images, and Chromium's and the server's
memory. It also logs each stage when it starts and ends (for example `capture: 438 ms`),
the main document's HTTP status and redirect chain (`main document:`), an `outcome:` line
per page (content, upstream error, or HTTP 200 with almost no content), and `watchdog:`
when the server ends a session's own blocked renderer (D-122).

**Automated tests** (no internet needed; they start Chromium, one at a time):

```
cd server && ../.venv/bin/python -m unittest discover -s tests -t .
```

### 5.5 Troubleshooting

| Message or symptom | Cause and fix |
|---|---|
| `Chromium did not start with its sandbox` at startup | Ubuntu 23.10+: the AppArmor profile is missing, not loaded, or names another path (after an upgrade, 5.2). Run `server/check_sandbox.py`. Also caused by a virtual-memory limit: do not run the server under `ulimit -v` |
| `a Chromium renderer runs without its sandbox` or `could not be verified` | the check found a renderer without seccomp, no_new_privs or its own namespaces, or could not read `/proc`. Do not use the server; run `check_sandbox.py` and report its output |
| `the Liberation fonts are not installed` | install `fonts-liberation` (5.1) |
| `Executable doesn't exist` | Playwright's browser is not installed for this Playwright version: `.venv/bin/python -m playwright install chromium-headless-shell` |
| the error document "the name could not be resolved" | the address is mistyped, or the server machine has no DNS or internet access |
| "refused: this server runs the pinned test browser" | the server was started without `--browser-config`: only local test pages open (5.10) |
| `the system browser is refused: ...` | the message names the cause: an old or unmaintained version, a file that others can write, an update outstanding for too long, a variable of the environment (5.10) |
| "refused: the address is not a public internet destination, ..." | the site resolves to a local or private address, or to a public one of the server's own computer or network; the network guard refuses those (5.3) |
| `The page took too long to process` | the request passed `--page-deadline`; the server ended the stalled page and the next address is served normally (a `watchdog:` line may appear in its log) |
| a page loads slowly or partially | the load event did not arrive within `--load-timeout`; the page is shown as it was |
| the client says the server is busy | more sessions than `--max-sessions` (default 4, in personal mode 1); a connection that was cut off counts until the server notices it, which can take a minute and a half; each session has its own Chromium (about 300 to 600 MB) |

### 5.6 Navigation (phase 2)

- **Links.** Links on real pages are clickable: the status strip shows the destination
  when the pointer is over one, and a click loads it (also links in pictures and links
  that wrap over several lines). A link that asks for a new window opens in the same
  window. Links to `javascript:`, `mailto:` and other non-web addresses do nothing. Every
  link goes through the same network guard as a typed address.
- **Back, Forward, Reload.** The server keeps the only history. Back and Forward load the
  page again (pages are not kept in memory); Reload loads the shown page again without a
  new entry. Typing the address of the shown page reloads it. The address bar shows the
  effective address, after redirects.
- **Stop.** Stop abandons the page being loaded at once; the shown page and its address
  stay, and nothing else arrives. A new address or link can be used immediately.
- **Errors.** A page that cannot be loaded is shown as a short error document, which is
  an entry of the history: Back returns from it, Reload tries again.
- **Fragments.** A link to another part of the shown page (`#section`) makes a new
  history entry without loading the page again, but the client stays at the top of the
  page: the protocol cannot yet tell the client where to scroll.

### 5.7 Differences from the synthetic server, and limits

- Real pages instead of built-in ones; nothing else changes for the client.
- No dynamic updates: the page is captured once after loading (and again after a resize);
  clicks on things other than links (buttons, scripts) do nothing.
- No forms, no downloads (nothing is offered), no fixed or sticky layers.
- Characters outside windows-1252 are mapped to close equivalents, or sent as small glyph
  bitmaps (phase 3, D-098); `?` remains only where a bitmap does not fit the budget.
- Not drawn: CSS background images, gradients, rounded corners, shadows. `<img>`, inline
  `<svg>`, `<canvas>`, `<video>` and small mask icons appear as pictures cropped from
  Chromium's rendering (phase 3, D-096), within the client's image budget.
- Frames (`<iframe>`) are not shown by default. With `--frames show` (D-212) their content is drawn as
  bitmaps. Links, buttons and checkboxes inside them can be clicked (D-214); each click is checked at every
  level of the frame. It is refused as stale when the frame moved, was covered, navigated, or changed what it
  shows since the page was sent. Frames that are partly transparent, transformed, scaled, or always changing
  are not clickable. Nothing inside a frame can be typed into. Elements with an ARIA checkbox, switch or
  radio role count as checkboxes, inside frames and out (D-215). After each frame scan the log has one line
  per frame document, giving the elements that look like controls but got no region, and why.
- With INTERACTION, after each conversion the log has a "no region (D-227)" line: the drawn pictures whose
  centre lies in no region, by reason; after the page was sent, a "no region, live" line gives the browser's
  hit test at their centre and where click, mouse, pointer and touch listeners sit (the element, an ancestor,
  the document, the window). Log only: clicks outside every region are still not sent.
- After a click, a frame that changed while its pixels were taken (an animation that had just started) would
  have no regions; the frame's visible state is read every 0.1 s until it holds still, and the page is then
  captured again, at most twice within 2.5 s, until the frame is read unchanged (D-228, D-229, "frame recovery"
  in the log). A frame that never stops changing keeps no regions and is not waited for again during that page
  load, until any later capture (a resize included) reads it unchanged (D-231).
- When the click's frame is still changing after the result, or starts changing within 3 s of it, the server
  keeps reading the frame while it has nothing else to do. Once the frame holds still for 0.3 s, it sends the
  page again by itself: a SAME_PAGE document with the regions back, the scroll position kept. This happens at
  most twice per click and within 15 s of the result (D-232, protocol §10.13.2). No refresh is sent if a text
  field on the page changed meanwhile, and anything the client asks for cancels the wait. "settle watch" and
  "automatic refresh" in the log.
- A page is laid out at the client's window width; a page wider than the window is
  clamped.

### 5.8 Memory limits: Chromium and the server's cgroup

Before D-205, a memory limit set on the server (a systemd unit's `MemoryMax`, a `systemd-run
--scope`, a cgroup's `memory.max`) did **not** necessarily limit its Chromium. When the server was
started from a desktop session, with a user D-Bus session bus reachable through
`DBUS_SESSION_BUS_ADDRESS`, each session's Chromium asked the user's systemd for its own unit,
`app-org.chromium.Chromium-<pid>.scope`, and moved into it, its other processes with it. This
was observed with Playwright's `chrome-headless-shell` build 1255; not measured again with later builds.

Since D-205 the server starts Chromium with its own environment except that address, which names
a socket that cannot exist (`/dev/null/splitweb-no-bus`; nothing is created for it): Chromium
cannot reach the session bus, and libdbus does not start a bus of its own. On the test host,
with a desktop session bus present, every Chromium process then stays in the server's cgroup
(`server/tests/test_containment.py`; with the earlier environment the same check finds all of
them in an `app-org.chromium` unit). This is containment, not a security boundary: a compromised
process of the same user can still reach the bus by its socket. It is verified on one host and
one Chromium build.

To see where Chromium runs while a session is open:

```
systemctl --user list-units 'app-org.chromium*'
cat /proc/<chromium pid>/cgroup     # compare with the server's /proc/<server pid>/cgroup
```

Other Chromium browsers of the same user use the same unit name; tell them apart by pid.
Size the host for `--max-sessions` times the per-session figure (5.5) plus the server either way.

These observations concern the headless shell. They have not been verified for the full
Chromium build or for Chromium running under Xvfb (D-204).

The server process itself does not return memory to the system after sessions end. In the
authoritative D8.5 host measurement (`docs/d/D8-VALIDATION.md` §9.10: three bursts of four
sessions in one server) it held 409 to 429 MiB after the second and third bursts and peaked at
505 MiB. The whole contained workload peaked at 1.73 GiB, about 0.36 GiB of which was the test
harness. These are one host and one workload. Size with headroom above them: Chromium per
session (5.5) times `--max-sessions`, plus at least 0.5 GiB for the server process. Whether the
server's memory stays bounded over long runs has not been established yet (D8.7).

### 5.9 Opt-in headed backend (experimental)

`browse.py --browser headed` runs Playwright's full Chromium build with a window, on a private
virtual X server per session, instead of the headless shell (D-204, D-206). The default,
`--browser shell`, is unchanged and needs none of this section. The headed backend exists for
sites that refuse the headless shell's identity (one news site in D-204); it changes no
identification on its own (`navigator.webdriver` stays true) and is not a general
compatibility fix. Its browser is Google's Chrome for Testing, with the same security caveat as
the headless shell (5.2, "Browser builds and security updates") and a non-free component
(`THIRD_PARTY.md`, "Browser builds").

**Not on Ubuntu 24.04.** Its `libxcb` 1.15 does not accept the private display's address, so the server refuses to start with this backend there; 1.17 (Debian 13) works. Use the
headless backend of the system source (5.10).

**Security.** Use release 0.5-B or later with this backend: in 0.5-A a page could send WebRTC
packets around the network guard, to private addresses too (D-236).

**Packages** (as root, once): `xvfb` (the virtual X server) and `bubblewrap` (`bwrap`, the
sandbox it runs in). **Browser** (as the server's user, or as root with
`PLAYWRIGHT_BROWSERS_PATH` for production, as in 5.2):

```
cd <repo>
.venv/bin/python -m playwright install chromium
.venv/bin/python -m playwright install --dry-run chromium
```

The second command prints, under "Chrome for Testing", the install location
(`chromium-NNNN`); the executable is `chrome-linux64/chrome` inside it.

**AppArmor** (only where `apparmor_restrict_unprivileged_userns` is `1`, see 5.2). Two programs
need user namespaces:

- `bwrap`: the distribution's bubblewrap package normally ships a profile for it (on Ubuntu,
  `bwrap-userns-restrict`; `ls /etc/apparmor.d/ | grep bwrap`). Without one, `bwrap` cannot
  create its namespaces, so the X server cannot start and the headed backend refuses to start
  (from the code path; not tried on a host without that profile).
- Chromium's full build: a profile like the one in 5.2, named `splitweb-chromium`, written to
  `/etc/apparmor.d/splitweb-chromium` with the full build's executable path, then loaded with
  `sudo apparmor_parser -r /etc/apparmor.d/splitweb-chromium`. The same warnings apply (exact
  path, upgrades, a directory the user can write, production deployment). Without it, the
  sandbox may still work when the server is started from a desktop terminal whose own program
  has a profile allowing user namespaces, because Chromium then inherits that label; started
  from SSH or a service manager it is expected to fail, and the server then refuses to start
  (not tried here). The server warns at startup when Chromium runs under the same AppArmor
  label as the server itself.

**Verify** (as the server's user, no `sudo`):

```
.venv/bin/python server/check_sandbox.py --browser headed
```

It starts a private X server and Chromium as the server does, and expects the same renderer
results as in 5.2 and `RESULT: sandbox enabled`.

**What the server does for each session.**

- It makes a private directory (mode 0700) under `$RUNTIME_DIRECTORY`, else
  `$XDG_RUNTIME_DIR`, else the temporary directory, with a fresh authorization cookie.
- It starts `Xvfb` inside `bwrap` with its own user, PID, network, IPC and UTS namespaces, a
  read-only `/usr`, a private `/tmp`, and only the private directory writable. `Xvfb` listens
  on no TCP port and no abstract socket, and MIT-SHM and XTEST are off. A check inside the
  sandbox refuses to start `Xvfb` unless its socket directory is the private one. The
  desktop's X server, its sockets and lock files are never touched.
- Chromium runs outside that sandbox with its own sandbox, and reaches the X server by the
  socket's full path (`DISPLAY=<directory>/x11/X1`) with `XAUTHORITY` naming the private cookie.
  Its environment is an allowlist: `HOME` (a private, temporary directory, D-264), `PATH`, `LANG=C.UTF-8`, `TZ=UTC`, the font
  directory variables, the two D-Bus addresses, which name a socket that cannot exist (the
  session bus as in 5.8; the system bus as well, so Chromium takes no logind inhibitor lock),
  and `PULSE_SERVER`, which does the same for the desktop's sound server. It runs with
  `--hide-scrollbars`, `--mute-audio`, `--disable-gpu` and `--use-gl=disabled` (software compositing,
  no host render device observed in validation), `--disable-webgl`, two switches that make the GPU
  process start its sandbox early and end without it (D-259), and `--ozone-platform=x11` (never Wayland).
  `bwrap` and `Xvfb` are taken from the server's `PATH`: it should hold only system
  directories.
- When the session ends, Chromium closes, the X server ends with its last client, and the
  directory is removed. On SIGTERM (or Ctrl+C) the server stops accepting connections and
  waits up to 40 s for its sessions to close in the same way; a session still blocked after that
  leaves its directory behind, and a second signal during the wait ends the process at once.
  This was tested with SIGTERM sent to the server's own process; a service manager that signals
  every process of the service at once was not tested. After an unexpected end (SIGKILL, the
  OOM killer), the sandbox ends with the server, and Chromium ends when the Playwright driver
  loses its connection. At the next start the server reports leftover X server sandboxes and
  private directories, and removes a directory only when its owner record proves it was left
  by a server that no longer runs and it holds exactly what the server creates; anything else
  is reported and left alone. The check assumes that every server sharing the directory runs in
  the same PID namespace (a server in a container would look gone: give it its own
  `RUNTIME_DIRECTORY`).

**Cost and limits.** Each session needs about 160 MiB more than with the headless shell (the
X server about 70 MiB of it, D-204); the X screen is the viewport, at least 1280×1024 and at
most 2048×1536. Verified on one host with one Chromium build (Chromium 159). Another process of the
same user that can read the private directory can connect to the X server: the directory's
mode and the cookie are the gates, not a boundary against code running as that user.

### 5.10 The system browser (D-235)

The system source runs a Chromium that the operating system installs and updates, and refuses one
that is not safe to use. The reference platform is Debian stable. **State:** the checks, the
configuration and their tests exist; the first full validation on Debian, the service definition and
the handling of an update during a session are still to come (`docs/d/SYSTEM-BROWSER.md`, section 11).

**Configuration.** A TOML file that belongs to root or to the server's user and that nobody else can
write, named with `--browser-config`:

```toml
[browser]
source = "system"
mode = "personal"       # an ordinary desktop account; without it "managed": a server with its own account
backend = "headless"    # or "shell" or "headed"; --browser overrides it
profile = "chrome"      # or "debian", or "generic", which also needs executable = "/absolute/path"
state_dir = "./state"   # optional: beside this file, so that both can be moved together; or an absolute path

[updates]
max_lag_days = 7        # may be lowered
```

- The **debian** profile finds the packages `chromium-headless-shell` (shell) and `chromium` (headed)
  and reads their versions and pending updates from the package manager.
- The **generic** profile takes any root-owned Chromium. It cannot know about pending updates or
  the age of the update lists, applies neither 7-day limit, and says so at startup: the operator must watch the updates. On Debian it is refused for a packaged browser.
- The **chrome** profile takes Google Chrome's own package (`google-chrome-stable`, stable channel) on any system with Debian packages, with the headless and headed backends. Chrome is
  proprietary software with Google's own terms; it is used only if you choose it. Its component for protected content (Widevine) is switched off in the temporary profile (D-249, D-262).
- The **headless** backend is the full browser without a window (Chrome's new headless mode). It needs neither Xvfb nor bubblewrap and is the preferred one (D-245).
- **Personal mode** serves one client at a time by default. If the package lists are missing or old it warns; managed mode refuses (D-253). A known update that is not installed for 7 days refuses in both. Every other
  check is the same.
- Name the browser's ELF executable, not a wrapper such as Debian's `/usr/bin/chromium`.

**Which browsers are here?** This names the installed ones, says why some cannot be used, and shows the settings for the others. It starts, chooses and changes nothing:

```
.venv/bin/python server/check_browser.py --list
```

**If the browser's sandbox cannot start** because the system does not allow it, the server and `check_browser.py` say which restriction it is and what can be done without an
administrator, and describe the smallest change that an administrator could make, with its meaning and how to undo it. Splitweb never makes such a change (D-263, 5.2).

**What is refused**, with the cause in the message and no fallback to another browser:

| Check | Refused |
|---|---|
| Files | the executable, its directory, `Xvfb` or `bwrap` not owned by root, writable by others or by the server's account; setuid; a script |
| Version | below the minimum of its major (156.0.8078.159, 159.0.8154.112), or a major that receives no fixes |
| Packages | not completely installed, at different versions, or from another repository than Debian's |
| Updates | a newer version known for 7 days and not installed. Only installing it ends the refusal; restarts, newer releases and old package lists do not |
| Update lists | managed mode, debian and chrome profiles (personal mode only warns): the archive's package lists signed 7 days ago or longer, missing, or without the browser's packages. A refresh that brings newer lists (`apt update`) ends the refusal at the next session; one that fails, or that finds the same old lists, does not. From 3 days on, and when the lists disappear, the server warns |
| Environment | a server running as root or with capabilities, or with `LD_*`, `PYTHON*`, `NODE_*`, `OPENSSL_*`, `PLAYWRIGHT_*`, `SELENIUM_*` or similar variables set; other unknown variables are removed |
| Clock | a system clock more than an hour behind the date of the package lists (personal mode only warns); after a reboot, a system clock behind the last time recorded. If the clock is right and the recorded time was wrong, run `check_browser.py` with `--accept-clock`; the time already counted is kept |
| Server files | the server's own code or Python packages changed while it runs: restart it |
| Running browser | another executable, another version than the package's, unexpected arguments, or foreign code mapped in any of its processes |
| Administrative policies | any file under `/etc/opt/chrome/policies` (Google Chrome) or `/etc/chromium/policies` (Chromium), whatever it says; with the generic profile, either. The server never changes or overrides such settings |
| Watching | the kernel gives no notification for the policy directories (limit `fs.inotify.max_user_instances`) |

**Landlock** (D-254, D-261) is an extra layer where the kernel offers it, never a condition. The log line of each session says what is applied:

| Kernel interface | Restricted | Not restricted |
|---|---|---|
| none, or version 1 to 3 | nothing | everything below |
| 4 and 5 (Linux 6.7 and later) | TCP connections to other ports than the network guard's; opening TCP ports | other addresses on the same port number, UDP, Multipath TCP, programs reached by a Unix socket file |
| 6 and later (Linux 6.12 and later) | also abstract Unix sockets, and signals to other programs | the same |

**During a session** a thread of the server watches the browser (D-260). The browser is ended at once, and the client shows the reason, when a policy file appears, when one of
the browser's processes runs without its sandbox, with a forbidden switch or from an unknown file, or when the server itself stood still for more than 3 seconds (it could not
watch meanwhile). Text that was typed in a page and not sent is lost then. For policies this is a race with the browser and no security boundary: a policy that lifts the proxy can be
effective for some milliseconds, and for as long as the server stands still.

**Qualification.** Before it accepts sessions, the server tests the browser on its own local pages, in a
separate process limited to 60 seconds. If a check fails, the server does not start, and the message
names the check.

| Checks | When |
|---|---|
| Boundary: sandbox, cgroup, environment, mapped code, network guard (TCP and WebRTC), no debugging port, no WebGL, no Widevine (with Google Chrome it is only reported), nothing left after closing | every start (about 3 seconds) |
| Functions: page conversion, link, button, text entry, frame of another site | a new or changed browser, library, font, driver, server version, configuration or kernel, or any package installed on the system (about 10 seconds) |
| Observations: version, codecs, identity, start time, memory | logged by `check_browser.py`; never a refusal |

A browser updated while the server runs is qualified when the next session starts; that session waits.
After a failure, sessions are refused, and the checks are tried again after a minute at the earliest. If a
package operation is in progress, the server tries again at its start, and otherwise at the next session.

**Check it yourself**, as the server's user and in the same way the server is started (from the service,
if it is one):

```
.venv/bin/python server/check_browser.py --browser-config <file>
```

It always runs every check and ends with `RESULT: accepted` or `RESULT: REFUSED: ` and the cause;
`--json` gives the same as data. A pass is stored for the server to reuse.

The updates seen, the date of the newest security lists and the last passed qualification are recorded in the configuration's `state_dir`, else in `$STATE_DIRECTORY`, else `$XDG_STATE_HOME/splitweb`, else
`~/.local/state/splitweb` (mode 0700). A damaged update record (`updates.json`) refuses the system source. Examine it before
removing it: without the record, or with another state directory, the time already passed is lost. `qualification.json` may be removed
at any time.

**Limit until a later phase:** a session that is already open keeps its browser after an update.
End the sessions, or restart the server, after the browser is updated.

## 6. Manual acceptance of the 8-bit palette (checkpoint 2.5e)

Automated validation passed on the Pentium 233 at 256 colours (`docs/BENCHMARKS.md`,
"D-110 final validation"). This procedure is the manual browsing check that remains.

**Server** (section 5; on the server machine, from the repository root):

```
.venv/bin/python server/browse.py --plaintext --host 192.0.2.10 --browser-config <file>
```

- `192.0.2.10` stands for the server's LAN address, `<file>` for the browser configuration (5.10).
- Wait for `listening on ...:8091`.
- Stop the server with Ctrl+C at the end.

**Client:**
- Copy the tested `SPLITWEB.EXE` to a local directory on the Windows machine. Check its
  SHA-256 against the package's `SHA256.TXT`.
- `SPLITWEB.INI`, `[network]`: `transport=plaintext`, `server=` the server's address,
  `port=8091`. The same can be set in **Settings, Connection**.
- Set the display to **256 colours** before starting the client.

**Pages:** type each address, check the result, and scroll to the end and back.

| Address | What to check |
|---|---|
| `www.google.com` | logo and buttons in their colours; text legible |
| `news.ycombinator.com` | orange header bar, grey and black text; links clickable |
| `g1.globo.com` | photographs recognizable (approximated colours are expected), red brand bar, headings legible |
| `en.wikipedia.org/wiki/Intel_80486` | images and the infobox; long scroll without seams or colour bands between strips |
| the vitalik.eth.limo article on sub-n-log-n multiplication (open it from the site's index) | formulas and diagrams as pictures; some formulas may be blank (image budget, a known limit) |

**Navigation and window:**
- On one of the pages:
  - follow a link;
  - use Back and Forward;
  - Reload;
  - press Stop during a load.
- Resize the window. The page is laid out again after a few seconds, with the same
  colours.

**Switching applications** (the palette check):
1. With a colourful page shown (G1 or Wikipedia), open another program that uses its own
   colours. Any image viewer or paint program showing a photograph will do.
2. Look at Splitweb in the background. Colours may shift to the nearest the other
   program leaves. They must stay recognizable, with no random or garbled colours.
   Scrolling in the background must work.
3. Click back into Splitweb. The original colours must return at once, exactly as
   before.
4. Repeat a few times, and minimize and restore both programs. Nothing should flicker
   repeatedly, and the window must not keep repainting by itself.

**Known limitations, not regressions:**
- **Approximated colours at 256 colours:** photographs at 256 colours are approximated
  (the halftone palette), and more so in the background.
- **Not drawn:** CSS background images, gradients, rounded corners and shadows. G1's
  hero photograph is a CSS background.
- **Not supported:** forms and buttons; frames are not shown. The scroll position is not
  restored on Back to another document.
- **Image budget:** blank formulas on very long formula-heavy pages.
- **Speed:** relayout after a resize takes seconds.
- **Display depth:** changing it while the client runs is not handled (restart the
  client).

**Regressions, to report:**
- colours that stay wrong after reactivation;
- garbled colours in the background;
- seams or colour bands while scrolling;
- repeated flicker or repainting;
- a crash or hang;
- anything that worked at 16 bits but fails only at 256 colours.
