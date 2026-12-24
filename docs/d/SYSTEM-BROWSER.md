# System browser: architecture, deployment and implementation plan

Status: approved with amendments (D-235, D-239, 2026-12-23). Phases 0 to 2 are implemented; phase 3 onwards needs
its own approval. Since D-241 this document describes the reference platform and managed mode; personal mode on ordinary
computers is prepared in `PORTABLE-TRIALS.md`. D-242 and D-243 change the rules for Chrome and the version floors; none of this is implemented. Section 11 states what is implemented.

## 1. Existing evidence
No new benchmark is proposed. What the recorded measurements already settle (Ubuntu host, unpacked
Debian packages, one local page, three passes; comparative figures):

| Question | Recorded result |
|---|---|
| Private memory per session, shell | Debian 73.8 to 74.1 MiB; pinned 66.6 MiB |
| Private memory per session, headed | Debian 177.2 to 177.8 MiB plus Xvfb 69.8; pinned 153.1 to 153.4 plus 69.7 |
| Browser start | Debian shell 89 to 91 ms; headed 375 to 379 ms |
| D-216 argument inventory | exact match for Debian's shell and headed builds |
| Cross-site frame click, CDP calls, sandbox, cgroup | passed in every run |
| Largest real page, headed | 2,150 MiB peak for the scope (one news site) |

Not covered, and to be **verified on the target** rather than benchmarked: Debian's kernel and AppArmor,
running under systemd, the server suites on the Debian builds, updates under a running server, and
Debian's own patches (section 8).

## 2. Architecture
| Part | Status | Responsibility |
|---|---|---|
| `browsing/sysbrowser.py` | new | discovery, ownership checks, identity of the installed browser, change detection |
| `browsing/updates.py` | new | known outstanding updates, kept across restarts |
| `browsing/qualify.py` | new | qualification checks and their stored result |
| `browsing/profiles/*.toml` | new | distribution data: candidate paths, package names, support rules |
| `browsing/launch_policy.py` | changed | separate rules for driver, pinned browser and system browser; same inventory |
| `browsing/chromium.py` | changed | launches a validated build; compares full path, device and inode |
| `server/check_browser.py` | new | the same checks from the command line; text or JSON |
| `browse.py`, session, worker | changed | options, refusal of sessions, replacement after an update |

Configuration (`--browser-config FILE`, TOML, read with the standard library; the file must be owned by
root or the server's user and not writable by others):

```toml
[browser]
source = "system"            # "pinned" (tests, development) or "system"
backend = "shell"            # "shell" or "headed"
profile = "debian"           # "debian" or "generic"
# executable = "/usr/lib/chromium/chromium-headless-shell"   # optional; required by "generic"
# minimum_version = "156.0.8078.159"   # upstream version; may raise the built-in floor, never lower it

[updates]
replace_within_hours = 24    # limit for sessions on a replaced browser; may be lowered (phase 5)
max_lag_days = 7             # longest time a known update may stay uninstalled; may be lowered
```

`--browser` keeps its meaning and overrides `backend`. `source` never falls back to the other.

**The pinned source serves local test pages only.** With it, the network guard refuses every destination
except the loopback origins given with `--allow-test-origin`. No option lifts this. Browsing real sites
needs the system source. `pinned` remains the default, so that tests need no configuration.

## 3. Discovery and ownership
1. Take the configured executable, else the profile's candidates in order. Debian:
   `/usr/lib/chromium/chromium-headless-shell` (shell) and `/usr/lib/chromium/chromium` (headed). `PATH` is
   never searched.
2. Require an ELF executable. Debian's `/usr/bin` wrappers are refused: `/usr/bin/chromium` adds flags
   from `/etc/chromium.d`, outside the launch policy.
3. Resolve links. The file and every directory above it must belong to root, must not be writable by
   group, others or the server's account, and the file must not be setuid or setgid.
4. Apply the same rule to the browser's directory (libraries, resource files, crash handler) and, for the
   headed backend, to `/usr/bin/Xvfb` and `/usr/bin/bwrap`.
5. After launch, `/proc/<pid>/exe` must match the validated path, device and inode, and every executable
   mapping must pass the rules of section 3.1. This closes the gap between check and use.
6. The system source uses an allowlisted environment for **both** backends (section 3.2).
7. The server refuses to run as root.
8. The Debian profile also asks `dpkg-query` for the owning package. The browser's package and
   `chromium-common` must be fully installed, at one package version. The generic profile skips this and says so.

### 3.1 Executable mappings
Checked for every process of the browser's session, from `/proc/<pid>/maps`, after launch and before any
client address is loaded. Only mappings with execute permission are judged; a process whose map cannot be
read fails the check.

| Executable mapping | Rule |
|---|---|
| File, not deleted | allowed when read-only, when its path passes section 3 rule 3, and when that path is still the mapped file (device and inode) |
| File, `(deleted)`, at launch | refused: the installation changed during the launch |
| File, `(deleted)`, later | an update, if the session recorded that device and inode at launch; otherwise the session's browser may not be used again (phase 5) |
| `memfd`, `/dev/shm`, `/dev/zero`, System V memory | refused, in every process |
| `[vdso]`, `[vsyscall]` | allowed when not writable: the kernel provides them |
| Anonymous (no name, `[anon:...]` or `[heap]`) | allowed only in a renderer: V8's generated code. The process must be a renderer **and** have the renderer sandbox. The name is not evidence: the process chooses `[anon:...]`, and the kernel writes `[heap]` by address alone |
| `[stack]`, any other name | refused |

- V8's code area covered the unused start of the heap, and was therefore named `[heap]`, in about one launch
  in ten (98 launches of three builds); always in a sandboxed renderer.
- Memfd and deleted mappings **without** execute permission are normal shared memory and are ignored.
- Browser, GPU, network, storage, zygote and crash processes showed no anonymous executable memory in
  either pinned build or in a distribution's Chromium 156 (development host, local pages). SwiftShader's
  generated code would appear in the GPU process, and D-216 disables its use for WebGL.
- Where a filesystem reports other device numbers in `maps` than in `stat` (btrfs, overlayfs), the file is
  mapped read-only by the server itself and the two `maps` entries are compared.
- What this shows: no foreign library or program was loaded when the check ran. It does not detect a
  later compromise of a running process.

### 3.2 Environment
**Finding.** The pinned shell backend passes the server's whole environment to Chromium; only the session
bus address is replaced. That is what D-205 decided and what `browser_env()` does. It was confirmed by a
launch: a harmless library named in `LD_PRELOAD` was mapped in all eight browser processes of the shell
backend, and in none of the headed backend, which uses the allowlist of D-206.

For the system source:
- both backends get an allowlist: `PATH`, `LANG`, `TZ`, `HOME`, the two bus addresses, the sound server's, the
  fontconfig variables and, headed, the private display;
- the server refuses to start when its own environment holds variables that change the dynamic loader, Python,
  Node.js, OpenSSL or Playwright (`LD_*`, `GLIBC_TUNABLES`, `GCONV_PATH`, `PYTHON*`, `NODE_*`, `OPENSSL_*`,
  `SSL_CERT*`, `PLAYWRIGHT_*`, `PW*`, `SELENIUM_*`, `DEBUG`, `DEBUG_*`);
- it removes every other variable that is not on its own short list, and fixes `PATH`, because the driver
  inherits what is left. The driver's mapped code is not checked: Node.js generates code by design. It is
  protected only by the ownership of the virtual environment, a deployment requirement (section 7) that the
  server does not check;
- `HOME` is a private directory made for that browser and removed with it. Debian's `chromium` looks for
  Widevine in `$HOME/.local/lib`, and the full browser does not start without a usable home directory.

## 4. Versions and compatibility
The **driver** (Playwright and its core) stays exact, as in D-216, because it decides the arguments.

**Two version numbers, never mixed:**
- The **upstream version**, four numbers such as `156.0.8078.159`, is what the browser reports through CDP.
  Floors, majors and `minimum_version` use it.
- The **package version**, such as `156.0.8078.159-1~deb13u1`, may have an epoch and a distribution revision.
  Only the package manager's own comparison orders it. Pending updates use it, so a revision that changes
  only a patch still counts as an update.
- With a package profile, the package version without epoch and revision must equal the version CDP
  reports. A difference means a half-installed or foreign browser, and is refused.

| State of the system browser | Condition | Result |
|---|---|---|
| Qualified | at or above its major's floor, major listed for this driver | boundary checks, then service |
| New major | newer than every major with a floor, or not yet listed for this driver | full qualification, then service; the notice appears at the server's start |
| Unsupported | below its floor; an older or skipped major without a floor; distribution release not supported | refused |
| Update pending | the package lists have shown a newer version for less than `max_lag_days` | service with a warning |
| Update overdue | the same, for `max_lag_days` or longer | new sessions refused |
| Update lists old (D-237) | the archive signed the newest security lists seen 7 days ago or longer, or none were ever seen | new sessions refused |
| Update lists ageing | the same, 3 days or longer; or the lists are gone and the last ones seen are younger than 7 days | service with a warning |
| Unknown update state | generic profile: no package lists | warning |

- Floors belong to a major: 156.0.8078.159 (Extended Stable) and 159.0.8154.112 (Stable). A single minimum
  would accept 157 or 158, which no longer receive fixes.
- The Debian profile accepts only Debian's own version format: no epoch, no backport, no other repository's
  revision. On Debian the generic profile is refused for a browser that belongs to a package.
- No major is listed as qualified until the phase 3 suites pass, so 156 counts as new until then.
- There is no upper limit. The remedy for a new major that fails is a Splitweb or Playwright update, never
  holding or downgrading the browser.
- The Debian profile names the releases it supports (now `trixie`). An end date is added when the next
  stable release is published; Chromium then has 6 months of support in the old one.

### Outstanding updates
The server records every package version newer than the installed one, with the time it was first seen, in
its state directory. The deadline runs from the **oldest** of these that is still not installed.
- A record ends only when that version, or a newer one, is installed.
- A newer release that supersedes a pending one is added; it does not restart the deadline.
- Missing, stale, empty or older package lists remove nothing.
- A change of the clock does not extend the deadline: while the system runs, the kernel's boot clock counts
  too. If the clock is more than an hour behind the last time recorded after a reboot, the system source is refused
  until the operator corrects it or, when the recorded time was the wrong one, accepts it. A clock that was
  behind and is then corrected adds the difference to the ages: early refusal, never a late one.
- A version keeps its age after it was installed, so going back to an older browser does not start from zero.
- An unreadable or altered record, or a state directory the server cannot write, refuses the system source.
- Versions from other suites (backports, testing, unstable) are not counted.

**Age of the lists (D-237).** An update can only be known from the security suite's lists, so their age has a limit as well.
- It counts from the date in the suite's signed index, not from the time of a refresh: a refresh that fails, or that reaches a
  mirror that stands still, does not lower it. Debian signs a new index at least every 7 days, because each one expires then.
- Only an index that says it is Debian's security archive counts, and only if that source's own list names every package of the
  browser, for this architecture. Fresh lists of another source do not hide old ones. The date and age are kept in the update record, so lists
  that disappear, a restart or a changed clock do not stop the time. Only newer lists reset it.
- Lists dated more than an hour after the system clock's time are refused: the clock is wrong.

A version withdrawn from the archive stays recorded until a newer one is installed. The server can only
know an update from the moment the package lists show it and the server looks: at its start, at each session
start and every hour. Removing the record, or moving the state directory, loses the time already counted.

### Qualification checks
All pages are local, and the network guard refuses every other destination, so an unproven browser reaches no
website, not even on its own account. The run is bounded to 60 s.

| Tier | Checks | On failure |
|---|---|---|
| **Boundary** (every start) | ownership and identity; environment; argument inventory; every renderer with seccomp, no_new_privs and its own user and PID namespaces; the GPU process and the services with seccomp and no_new_privs, except the three that Chromium itself runs without a sandbox (network, audio, video capture; D-260); no administrative policies; all processes in the server's cgroup; no contact with local TCP and UDP sockets that the network guard must protect (HTTP, WebSocket, beacon, WebRTC); no TCP debugging port; no WebGL; Widevine absent; nothing left after closing; headed: private X server only | refuse to start |
| **Function** (new or changed browser) | the CDP methods the server uses; page, frame, layer, image and text fixtures convert to the expected objects; link, button, text entry and cross-site frame click | refuse to start |
| **Observation** (new or changed browser) | codecs, identity, pixel differences, start time, memory | record and warn |

The checks run in a process of their own, because a browser that does not answer cannot be interrupted from
inside; at the limit the server ends it with every process it started, a hung browser included. A failed run is
not repeated for the same browser within a minute, and it ends an earlier pass.

At **every session launch**: identity, version, arguments, cgroup and renderer sandbox, before the first
client address is loaded. A library that the qualification also saw must be unchanged; one it did not see must
pass section 3.1. Renderers that start later in the session, for a frame or page of another site, are not checked individually.

### Reuse of a qualification
A passed function tier is reused only while its key is unchanged. A failure is never stored. The key covers:

| Group | Contents |
|---|---|
| Browser | path, device, inode, size and times of the executable and of every file in its directory; package versions |
| Libraries | the same identity for every file mapped executable in any browser process during the qualification; the loader's cache and preload file |
| Fonts | Liberation files, fontconfig configuration |
| Headed | `Xvfb` and `bwrap` |
| Driver | identity of every installed Python package file, the bundled Node.js and driver included, and of the Python program |
| Splitweb | contents of all server code, launch policy, floors and profiles included |
| Packages | the package manager's own state file: any installation or update on the system |
| Configuration | backend, the configuration values, the browser's system policy and preference files |
| System | kernel release, distribution release, user-namespace and AppArmor settings |

If the server's own code or its driver changes while it runs, new sessions are refused until it is restarted:
the checks would test other code than the one that serves. Linked directories are followed.

The boundary tier is never reused: it runs at every start, and its per-session part at every launch.

## 5. Updates and browser restart
**Installation** is the operating system's job (`unattended-upgrades`, security origin, daily). The server
never installs, holds or downgrades packages.

**Detection:** at each session start, before each navigation and every 60 s, the server compares the
executable's identity. It also looks for deleted files in the browser's mappings, which reveals updates
to system libraries (FreeType, HarfBuzz, NSS, OpenH264) that leave the browser's version unchanged.

**After a change:**
1. No new browser starts until the packages are fully installed. New sessions wait up to 5 minutes, then
   are refused with the reason.
2. The new browser is qualified. If it fails, new sessions are refused; the server does not use the old one.
3. A running session may keep the previous browser for up to 24 hours. It changes at its next **safe
   top-level navigation**: the user opens an address or a link, or uses Back, Forward or Reload, while no
   load, interaction or settle watch is in progress. The old browser and its X server end completely before
   the new one starts. Address and history survive, because the server holds them; cookies do not.
4. A navigation started by the page itself, a form submission above all, is never a replacement point, and
   nothing is ever submitted again. Only the address of a history entry is loaded.
5. Text entered since the page loaded is pending input. The replacement never discards it on its own: only
   the user's own navigation leaves the page, as in any browser.
6. At 24 hours the session ends even with pending input, because the limit is a security limit. The user is
   told beforehand and at the end. **Deferred to phase 5 (D-239):** forms not yet submitted at the limit, how the
   client shows this, and whether that needs a protocol change (protocol first).

Step 3 is a small part of ROADMAP section G and adds no memory-based recycling. Kernel updates need a
reboot, which the operator schedules; the server only reports that one is pending where the system says so.

## 6. Sandbox, containment and system service
- **Chromium's sandbox** uses unprivileged user namespaces. The setuid helper package `chromium-sandbox` is
  not installed, and a renderer without its own user namespace is refused.
- **AppArmor.** The server reads `apparmor_restrict_unprivileged_userns` and, where present,
  `unprivileged_userns_clone`, and reports both. RUNNING.md expects no restriction on Debian; to be
  confirmed. Where there is one, a profile for the exact root-owned path is needed. Ubuntu's stock
  `chromium` profile does not cover the headless shell. A label inherited from the launching session is an
  error for the system source, not a warning.
- **Xvfb and bubblewrap** are needed only by the headed backend, unchanged from D-206.
- **Launch policy** (D-216) applies unchanged to both sources.
- **Same-user limit.** All sessions run under one account. The sandbox, not the account, separates a
  compromised renderer from the others.

systemd service, to be verified setting by setting:

| Setting | Value | Reason |
|---|---|---|
| `User` | dedicated account, no login | no other data within reach |
| `NoNewPrivileges` | yes | also disables any setuid helper |
| `KillMode`, `TimeoutStopSec` | `mixed`, 60 s | SIGTERM to the server only; its orderly limit is 40 s |
| `MemoryMax`, `MemorySwapMax`, `TasksMax` | 3G, 0, 2048 | one headed session, from the recorded peak |
| `OOMPolicy` | `continue` | losing one renderer must not stop the service |
| `RuntimeDirectory`, `StateDirectory` | private, 0700 | X server directories; qualification record |
| `ProtectSystem`, `ProtectHome`, `PrivateTmp` | `strict`, yes, yes | read-only system |
| `RestrictNamespaces`, `MemoryDenyWriteExecute`, `PrivateUsers` | not set | would break the sandboxes, V8 or the ownership check |
| `ProtectKernelTunables`, `ProcSubset` | test first | a partly masked `/proc` can stop bubblewrap mounting its own |

**Network.** The guard (D-092) stays. A second, independent layer belongs to phase 4 (D-239): the operating system's
packet filter refuses private, link-local and multicast destinations and all UDP to the service account, except its
resolver and replies to clients. On the computer itself it allows only the loopback ports that the server and its browsers use: traffic
to the computer's own public address is local traffic too (D-240). The guard reads the kernel's routes, so
the service must keep access to `AF_NETLINK` sockets. It must hold when the guard or the browser's proxy settings fail (as in D-236),
so its test sends traffic that does not go through the guard. It also covers what the guard cannot know, such as a network's own
NAT64 prefix. The listening port accepts client addresses only.

## 7. Deployment requirements (reference: Debian 13)
| Item | Requirement |
|---|---|
| Virtual machine | amd64, 2 virtual CPUs, 4 GiB RAM, 20 GiB disk; no desktop; no shared folders |
| Packages, shell | `chromium-headless-shell`, `fonts-liberation`, `python3` (3.13), `python3-venv`, `unattended-upgrades`, `nftables`, `debian-security-support` |
| Packages, headed | also `chromium`, `xvfb`, `bubblewrap` |
| Not installed | `chromium-sandbox`, Playwright's browsers, any Widevine file |
| Archives | `trixie`, `trixie-updates`, `trixie-security` with Debian's keys; no third-party source |
| Splitweb | root-owned checkout and virtual environment, read-only for the service |
| Policies | `/etc/chromium/policies/managed` empty, or deliberately defined and recorded |
| Snapshots | one clean and one per accepted state; never used to return to an older browser in service |

Playwright's bundled Node.js is not updated by Debian. It handles only the browser pipe; it stays covered
by the exact driver pin and by prompt Playwright upgrades.

**Other distributions** need a maintained Chromium at a root-owned path, user namespaces and the generic
profile. The headless shell may not exist there; the headed backend is then the choice. Snap and Flatpak
builds are outside this design.

## 8. Risks specific to Debian's builds
- `is_cfi=false`: Debian builds without control-flow integrity. Whether the pinned build has it was not checked.
- Debian patches `chromium` to block third-party cookies by default. This may change sign-in and
  verification frames in the headed backend; compare with the pinned build on local fixtures.
- System FreeType, HarfBuzz and libjpeg may change text positions and pixels.
- **Background requests.** A distribution's full Chromium 156 asked for `accounts.google.com` and
  `update.googleapis.com` on its own within 35 s of its start (development host, everything refused by the
  guard); neither pinned build did. In service they would pass the guard like any public address. Domains are not
  blocked wholesale (D-239): the requests are measured on Debian's builds in phase 3, and each one is judged by itself.
- Debian could stop building the headless shell. The headed backend is the alternative, at a higher cost.

## 9. Documentation and licensing
- `THIRD_PARTY.md`: a "System browser" section (source package, `main`, no Widevine, codecs including H.264
  and AAC); B1 and B2 closed for production on acceptance, still open for the test builds.
- The AVC question is not solved by Debian: its build decodes H.264 and carries no patent licence from
  Google. Paid or shared services still need their own review.
- Splitweb distributes no browser. Publishing a VM image would be redistribution and needs a new review.
- `docs/RUNNING.md`: source selection, Debian installation, service, updates, troubleshooting. `README.md`,
  `ROADMAP.md` and `DECISIONS.md` accordingly.

## 10. Regression testing
1. **Pinned builds:** the existing suites, on local pages, on both backends, for every code change.
2. **System browser:** the same suites with `SPLITWEB_TEST_SOURCE=system` and `SPLITWEB_TEST_BROWSER_CONFIG=<file>`, once
   for each `SPLITWEB_TEST_BROWSER` (D-238; `server/tests/__init__.py`). The run ends at once if that browser cannot be used, and
   every test that needs a browser fails if its qualification does; every launch is compared with the request and recorded, and only local pages can be reached. Protocol objects and behaviour must
   match. Each pixel or metric difference is listed and explained; no general tolerance is added.
3. **After each browser update:** automatic qualification; a new major also gets the full suites, and joins
   the qualified list when they pass.
4. **Negative tests** (temporary files and mocks): wrong owner, writable parent, wrapper script, replaced
   file, version below the floor, mixed package versions, unexpected argument, missing sandbox, process
   outside the cgroup, failed qualification, expired support.
5. **Update tests** in the VM: from 156.0.8078.79 (`trixie`) to the current security version, idle, during a
   load and with an open session.

## 11. Implementation plan
Each phase is a separate checkpoint and ends with a review.

| Phase | Content | State |
|---|---|---|
| 0 | Decision and this design into `docs/` | done |
| 1 | `sysbrowser.py`, `updates.py`, split version rules, configuration, pinned source limited to test pages, negative tests | done; reviewed; accepted 2026-12-23 on condition of a review of the later changes |
| 2 | `qualify.py`, `check_browser.py`, per-session boundary checks; independent security review | done; reviewed; accepted 2026-12-23 on the same condition |
| 3 | Debian VM; both suites on Debian's builds; differences explained | platform approved, plan in `SYSTEM-BROWSER-VM.md`; creating the machine needs approval |
| 4 | Service unit, independent network containment by the operating system, containment checks under systemd | needs approval |
| 5 | Update detection and browser replacement; update tests | needs approval |
| 6 | Documentation, licensing records, closing B1 and B2 for production | needs approval |
| 7 | Operator's browsing session from the real client; acceptance | needs approval |

Until phase 5, a running session is not moved off a replaced browser and the 24-hour limit is not enforced.

## 12. Acceptance criteria
1. The pinned suites pass on both backends with no change in expected results.
2. Every negative test is refused with a message naming the cause; none starts a browser that receives a
   client address.
3. On Debian, both backends pass all boundary checks under systemd, not only from a terminal.
4. The server suites pass on both Debian builds, or each difference is explained and accepted.
5. After an update, no new session uses the old browser, and open sessions change at the next navigation
   or close within the limit, with history kept and no form sent twice.
6. An update that changes only a system library is detected.
7. An update during a load, and one interrupted half-way, never mix browser versions.
8. An unlisted major is qualified without a code change; a failing one is refused with no fallback.
9. Stopping the service leaves no process, X server or private directory; killing it leaves nothing after
   the next start.
10. The service account cannot write to the browser, the checkout or the environment, and cannot reach
    private addresses.
11. Widevine is absent in both backends; package names and versions are recorded.
12. The headed scope stays below 3 GiB on the pages of the recorded measurements.
13. `reuse lint` is clean, and the licensing and running documents match what is deployed.
14. The operator accepts a manual browsing session.

## 13. Decisions taken
1. D-235 and this architecture, with the amendments worked into the sections above.
2. New sessions are refused once a known update has been outstanding for 7 days.
3. Running sessions may keep the previous browser for up to 24 hours.
4. Phases 0 to 2 are done on the development host, with local fixtures, before a virtual machine exists.
5. New sessions are refused without security lists younger than 7 days (D-237).
6. The tests name the browser they run and never fall back (D-238).
7. D-239: Debian stable is the reference virtual machine; the 24 hours stay; unsent forms wait for phase 5; independent
   network containment in phase 4; no wholesale blocking of domains.
