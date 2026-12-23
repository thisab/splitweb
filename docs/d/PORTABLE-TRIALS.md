# Portable server, stage 1: experiments

Status, 2026-12-23: round A done and accepted, results in section 8. Round B done in a virtual machine and accepted
as experimental validation, results in section 9. The plan that follows from them: `PORTABLE-PLAN.md`.

**Purpose.** Find out, before any production code, whether the portable directory, Google Chrome and new headless work, and what the
smallest useful release has to contain. Each experiment answers one question, with a result that changes the plan.

## 1. Rules
- Experiments run in copies outside the repository (`git archive` of a named commit). Changes to such a copy are kept as patch files with
  the results. No production file changes; what proves useful is written again, reviewed and tested.
- Pages are local test pages. The network is used only to fetch the files named here, by hash or from signed archives.
- The browser's sandbox stays on. A check that refuses something is a result, not an obstacle to remove. Where a later question can
  only be answered behind a refusal, the copy reports that check instead of enforcing it, and the result says so.
- Nothing is installed or changed on the development host. The user's own configuration and home directory are not used: experiments get
  a temporary home.
- Memory limits as for every suite; one memory-heavy run at a time.

## 2. What is known already
| Fact | Source |
|---|---|
| The pinned wheels exist for CPython 3.12 to 3.14 on x86_64; NumPy requires 3.12 or later | PyPI metadata, 2026-12-23 |
| A relocatable CPython 3.14.11 is a 33 MB download with a published SHA-256 | python-build-standalone, release 20261215 |
| Ubuntu 24.04 and 26.04 desktops contain wget, tar, gzip, `sha256sum`, bubblewrap, fontconfig and the Liberation fonts; not curl, not Xvfb | Ubuntu's image manifests |
| Google Chrome's package requires the Liberation fonts and wget; its archive has a signed, dated index (Origin `Google LLC`) | the archive's package data |
| Ubuntu 24.04 has an AppArmor profile for Chrome in its base package; bubblewrap's is only among the extra profiles, and is not active. Ubuntu 26.04 has both active | Ubuntu's package file lists |
| Headed Chromium 156 of a third-party archive passes the suites on Ubuntu 26.04, except for tests of the version floor | dry run, 2026-12-23 |
| New headless passed a click in a frame and the sandbox check in a probe; the launch inventory refused it for extra switches | D-204, probe of 2026-12-22 |
| Chromium adds those switches itself, not the driver | round A, section 8.4 |

**Consequence for Ubuntu.** With new headless, a user needs one package beyond the standard desktop: the browser. With the headed backend, Xvfb
as well, and on 24.04 an administrator has to activate bubblewrap's profile.

## 3. Can the first start do without the system's Python?
Yes, by design; experiment E2 has to confirm it. The launcher is a POSIX shell script that uses only wget or curl, `sha256sum`, `tar` and `gzip`:

1. Fetch five files into a temporary directory: the interpreter's archive and four wheels, each from a fixed address in a lock file.
2. Check each against its SHA-256 in the lock file before anything else reads it.
3. Unpack the interpreter. Its own pip installs the four wheels from the local files, without an index and without resolving
   dependencies. (Unpacking wheels by hand would lose the permission to execute Node.js.)
4. Rename the finished directory into place in one step. An interrupted start leaves nothing that looks finished.

| Alternative | Why not |
|---|---|
| The system's Python fetches the files | one more requirement, in versions that differ; wget or curl is needed on fewer conditions |
| The interpreter inside the archive | redistributes CPython and OpenSSL: the deferred decision |
| A static download program or uv | another third-party program to distribute or fetch first |

The deferred complete archive is the same directory with the five files already in it, so nothing of this is lost later. If neither
wget nor curl exists, the launcher names the five addresses and where to put the files.

## 4. Experiments
Priorities follow the decisions. Round A runs on the development host without any system change. Round B needs the virtual machine.

### E1. Relocatable Python and the integrity of the qualification (round A)
**Question:** do the server and its qualification behave the same from a moved directory, and does the key notice changes to the bundled Python?

| Step | Passes when |
|---|---|
| Build the directory; run both suites on the pinned builds with its interpreter, started with `-I -B` | same results as the repository's environment |
| Move the directory; repeat a sample of the suites, from a path with a space and an accented letter, and from a read-only directory | same results; one new qualification after the move, none at the next start |
| Put a false Pillow and Playwright into the temporary home's own package directory | neither the server nor the qualification child loads them; both report the same module search path |
| Change one file of the bundled standard library, then one shared library of it | **expected to fail today:** the key does not see it |
| In the copy: add the interpreter's whole directory to the key, by the method already used for the installed packages | both changes force a qualification; cost at start under 0.2 s |
| Start with variables that refuse the start today, through a launcher that builds a clean environment | the server starts; the browser's environment is the allowlisted one |

**Decides:** the portable directory itself. If it fails, stop: the direction is reviewed again.

### E2. First start without system Python (round A)
**Question:** is a small shell launcher reliable enough?

- Cases against a local server: wrong hash, truncated file, connection lost, stopped half-way, two starts at once, no space, read-only
  directory, no network at a second start, only wget, only curl, neither, no `python3` in the path, a proxy, a user's pip configuration that
  names another index.
- Shells: dash and bash. One complete run from the real addresses.

**Passes when** every failure ends with one clear message and no usable-looking remains, no file is used before its hash is checked, and the script
stays below about 200 lines. **Otherwise** the system's Python is accepted as a requirement for the first start.

### E3. Existing Chromium and Google Chrome (Chromium in round A, Chrome in round B)
**Question:** which checks does each browser pass, unchanged?

| Step | Browser |
|---|---|
| `check_browser.py`, then both suites with `SPLITWEB_TEST_SOURCE=system` | Chromium as installed on the host, headed; Google Chrome stable, headed |
| Each check listed: ownership of all files, launch arguments, mapped code, sandbox of each renderer, process group, leftover processes, UDP, Widevine | Chrome |
| Its own requests during 30 minutes with an empty page and 30 with a local page, all refused by the guard and logged | Chrome |
| Processes, private memory and start time per session, three runs | both |
| Whether the package lists give version, date and origin as the Debian profile reads them | Chrome |

Chrome is selected by the configuration file in every run. One run without that selection must not use it.

**Passes when** only the Widevine check needs another result. Any other refusal is described with its cause; no check is relaxed to pass.

### E4. New headless (pinned Chrome for Testing and host Chromium in round A, Chrome in round B)
**Question:** is it as safe and as faithful as the present backends, and can its launch arguments be checked over several versions?

1. **Origin of the switches.** Compare what the driver passes with the process's own command line. This settles who adds them.
2. **Stability of the switches** over majors: 156 (host), 159 (pinned and Chrome stable), and Chrome's beta and canary versions, 161 and 162 today.
3. **Security:** every boundary check, the WebRTC and UDP test, code in the graphics process with `--disable-gpu` and without.
4. **Compatibility:** both suites; geometry, layers and pixels of the local fixtures against the headless shell and the headed backend.
5. **Resources:** private memory, processes, start time against the headed backend with its X server.

| Result | Consequence |
|---|---|
| all boundary checks pass, differences are explained, the switches are the same in all versions or follow a fixed pattern | recommended for the first release |
| the same, but the switches change between versions | not in the first release: each browser update could stop the server |
| any boundary check fails for a reason in the browser | not used; D-204 stands |

### E5. Ubuntu 24.04 desktop (round B)
**Question:** what does an ordinary installation refuse?

- Headed backend without bubblewrap's profile, then with Ubuntu's own copy of it activated by an administrator, then restored.
- Chrome's sandbox under Ubuntu's own profile, headed and new headless.
- Starts from the desktop's terminal, the file manager, a menu entry, a text login, SSH and an editor's terminal. For each: environment,
  capabilities, AppArmor label, process group, and which check refuses, if any.
- A configuration file created with the distribution's default permissions.

**Passes when** at least one backend works from the desktop's terminal without a change to the system's security settings.

### E6. First start as a user sees it (round B)
**Question:** does someone get from the download to a page on the old computer without reading documentation?

- A prototype of the messages, on the results of E1 to E5: no browser, Snap Chromium only, Chrome present but not selected, missing Xvfb, port in
  use, no network, choice of the network address, connection address.
- One person who does not know the steps, and the operator. Only the archive and one sentence are given.

**Measured:** number of actions, minutes, each place where the person stops. **Passes when** the connection address appears after at most five
actions once a browser is installed, and nobody needs the documentation.

### E7. Dependencies and licences (round A)
- Lock file: address, size, SHA-256 and publisher of the five files; the hashes compared with those that the publishers state.
- Contents of the small archive: the project's own files only, checked against a list.
- Licences of what the user downloads, recorded as external dependencies, not redistributed: CPython's build with its bundled
  libraries, among them Berkeley DB; the wheels as recorded in `THIRD_PARTY.md`.
- Known vulnerabilities of each pinned version. Today one is listed for Pillow 13.0.0 (CVE-2026-137940), in `ImageMath`, which the server
  does not use; there is no corrected release. In the browsing server Pillow opens only PNG images that Chromium made.
- Chrome's terms read again by a person, on the day of the decision.

**Passes when** every file has a publisher, a hash and a licence entry, and nothing third-party is in the archive.

## 5. The virtual machine for round B
| Item | Proposal |
|---|---|
| System | Ubuntu 24.04 from Ubuntu's signed cloud image (0.6 GB), with the minimal desktop installed. The desktop's installation image alone is 5.8 GB; with its disk it would break the free-space limits |
| Difference to an ordinary installation | the same kernel packages, AppArmor package and desktop; the package list is compared with the desktop image's manifest, and differences that matter are installed |
| Size | 2 virtual CPUs, 4 GiB of memory, dynamic disk of 20 GiB, about 10 expected in use |
| Screen | through the host's virtual machine viewer, for E5 and E6 |
| Limits, watcher, networks, filters | as in `SYSTEM-BROWSER-VM.md`, sections 2 and 3: an installation state and a closed state |
| Archives | Ubuntu's, and Google's for Chrome with its signing key, inside the machine only |
| Snapshots | clean desktop; with Chrome; with bubblewrap's profile |
| Afterwards | shut down; removal is one documented step |

The Debian machine is not needed for stage 1. Debian's own builds are checked before the release, on the plan that exists. Mint, Fedora
and others follow after the first release, or in live sessions if time permits.

## 6. Order and stop points
| Round | Experiments | Needs | Ends with |
|---|---|---|---|
| A | E7, E1, E2; then E4 on the pinned and the host's Chromium; E3 for Chromium | approval of this plan; about 110 MB of downloads into a private directory | report; stop if E1 fails |
| B | E5, E3 for Chrome, E4 for Chrome, E6 | approval of the virtual machine and its installation network | report, independent security review, decision on new headless and on the release's content |

Results go into this file as they are accepted. The maintenance release 0.5-B is separate: it neither waits for this plan nor receives
anything from it.

## 7. The smallest useful release
**Aim:** a person with an ordinary Ubuntu or Debian desktop starts the server and reads the address to type into the old computer.

| Essential | Why it cannot wait |
|---|---|
| Small archive, launcher, lock file; x86_64 only | the product requirement |
| Clean environment and `-I -B` in the launcher; bundled Python in the qualification's key | without them the checks do not cover what runs |
| Personal mode: one session, 7 and 30 days for package lists | D-241 |
| Two version floors | D-243; one floor refuses current distribution packages |
| Chromium on Debian 13; Google Chrome on Ubuntu, selected by the user | without Chrome, Ubuntu has no browser |
| Listening address chosen at **each** start, never all interfaces; clients only from that network; address printed | nothing is remembered, so no network has to be recognised |
| Messages for: no browser, only the Snap, missing package, port in use | the usual first failures |
| Checksums, removal, the costs of personal mode in the documentation | needed to install and to judge it |
| Suites with the system source on Ubuntu 24.04 and Debian 13; independent security review | acceptance |

| Depends on stage 1 | If yes | If no |
|---|---|---|
| New headless | in the release; Ubuntu 24.04 needs only Chrome | headed backend; Xvfb needed, and on 24.04 an administrator's step, which the documentation explains |
| Pending updates read from Chrome's package lists | in Chrome's profile | the generic profile's limits, documented |

| Optional, later | Reason |
|---|---|
| Remembering approved networks, menu entry, start with the computer | comfort; the first needs a safe way to recognise a network |
| Profiles for Debian 12, Mint, Fedora, Arch | the generic profile serves where the headed backend or new headless works |
| Guide and helper for WSL2 | separate work on real Windows systems |
| Complete archive, .deb, arm64 | on demand |
| Notice of new versions beyond the build's age | needs a decision on network requests |
| Managed mode's service and containment | reference platform, D-239 |

**Code that changes for the essential part:** `browserconf.py` (mode, Chrome profile), `launch_policy.py` (floors), `sysbrowser.py` (limits, Widevine's
result), `qualify.py` (key, Widevine's result), `browse.py` and `swcore/session.py` (address, allowed clients, port message), one new profile, the launcher.
With new headless also `chromium.py`. Page conversion, images, frames, interaction, protocol, network guard and X server stay as they are.

## 8. Results of round A (2026-12-23)
Development host: Ubuntu 26.04, Chromium 156.0.8078.149 of a third-party archive, and the two pinned 159.0.8154.6 builds. The trial copies contain the
server of commit `a048a2c`; the prototypes are not production code. No physical client took part.

**In short**
- **E1 and E2 pass:** the portable directory works, and the first start needs no Python on the system.
- **New headless passes every boundary check** and draws the same pixels as the headed backend. Its switches differ between the two versions seen, so
  the condition of section 4 is not yet met.
- **The qualification has to cover the bundled Python,** as expected. It costs about 0.12 s per start.

### 8.1 Sizes and times
| Measured | Value |
|---|---|
| Small archive | 286 KB, 65 files |
| Downloaded at the first start | 111 MB, five files; 6.7 s from the real addresses on this connection |
| Installed | 352 MB, 6,165 files |
| Fetching from a local server, checking and installing | about 8 s, of which the packages take 4.9 s |
| First start of the server after that, with the qualification | 10.9 to 11.2 s, four runs |
| Later starts, until the address is shown | 3.4 to 3.6 s, eight runs |
| Checking all installed files, at each start (included above) | 0.18 s |

From the unpacked archive to the address this adds up to about 25 s here. That is a sum: no single run did all of it from the real addresses, because it would
have fetched the 111 MB again. Instead, wget and curl each reached all five addresses and reported the expected sizes.

**Actions:** unpack, start, choose the network: three, and a fourth where Google Chrome has to be allowed. Installing a browser is not counted.

### 8.2 First start and failures (E2): 24 of 24 cases as intended
| Case | Behaviour |
|---|---|
| Only wget, only curl, no `python3`; dash and bash | works |
| Neither wget nor curl | names the files and where to put them |
| Connection lost | what arrived is kept; the next start continues from there, with both programs |
| Killed twice during the installation | nothing looks finished; the next start completes it |
| Wrong content | fetched once more, then refused; nothing of it is unpacked |
| No network after a successful installation | starts normally |
| No network, no space, read-only directory at the first start; two starts at once | one clear message |
| Directory moved to a path with a space and an accent; read-only at later starts | works |
| File changed, missing or added in the installed Python or packages | refused, with the file's name |
| The user's pip configuration and hostile variables | no effect; the server receives five variables |

- The launcher has 75 lines. A proxy was not tried.
- The check of the installed files finds damage and incomplete copies. It does not stop somebody who can write to the directory: that person can also
  change the list or the launcher.
- The list covers the installed Python and its packages. A changed file of the server itself is not refused, but it forces a new qualification.

### 8.3 Portable Python and the qualification (E1)
- **Both suites pass** with the pinned builds, from a path with a space and an accent: 669 tests each, 6 skipped, no failure.
- With `-I -B`, a false Pillow and Playwright in the home directory are ignored, by the server and by the qualification's child. Without `-I` the false package
  is loaded.
- *Corrected by round B:* the qualification's child process has to run with `-B` too. Without it the child writes bytecode caches into the bundled Python; the copies
  of round A already had them, so it was not seen (9.2).
- **Today's key does not notice** a changed file of the standard library or a changed `libpython`. With the interpreter's directory in the key, by the existing
  method, it notices both: 213 instead of 96 ms.
- Moving the directory causes one new qualification, and the next start none. Changing permissions causes one as well.
- Under `-I`, `check_browser.py` does not find its own modules. The release needs a small correction for that.

### 8.4 New headless (E4) and Chromium (E3)
**Origin of the switches:** Chromium's own program adds them.

| Added by Chromium | 159 pinned | 156 on the host |
|---|---|---|
| `--noerrdialogs`, `--ozone-platform=headless`, `--ozone-override-screen-size=800,600` | yes | yes |
| `--disable-gpu`, if it is not given | yes | no |
| `--use-angle=swiftshader-webgl` | no | yes, even with `--disable-gpu` |

**Security.** On the host's Chromium, new headless and headed both pass every boundary and function check of the qualification: arguments, environment,
processes, mapped code, renderer sandbox, no WebGL, no Widevine, no debugging port, network guard with WebRTC, nothing left after closing. In the graphics
process there is no generated code, with `--disable-gpu` or without.

**Version floor.** The host's Chromium is older than the floor for major 156, so production code refuses it. The floor was lowered in the copy only.

**Compatibility**
| Suite, 669 tests | Result |
|---|---|
| Host's Chromium, headed | no failure except two tests of the version floor, which the lowered floor explains |
| Host's Chromium and pinned build, new headless | the same two, and three tests that expect the full browser's behaviour only under the name `headed`: frames of other sites in their own process, and the browser's name. With this expectation corrected in the copy, their modules pass |

Of 69 local pages, 68 (pinned) and 67 (host) are drawn the same way in each of two runs. On all of these, new headless and headed give the same pixels and
the same positions. The headless shell differs from both on three pages, one of them in positions.

**Resources,** three runs each on a quiet machine, one page open:

| Browser | Start, ms | Private memory, MiB | Processes |
|---|---|---|---|
| Pinned shell | 375–399 | 200 | 9 |
| Pinned headed, with its X server | 562–593 | 290–293 | 15 |
| Pinned new headless | 490–514 | 273–277 | 12 |
| Host headed, with its X server | 790–839 | 268–269 | 15 |
| Host new headless | 675–687 | 243–245 | 11 |

New headless saves about 6 to 9% of memory and 12 to 17% of the start time. **Its real advantage is that it needs neither Xvfb nor bubblewrap.**

**Consequence.** A comparison with one exact list would let a browser update stop the server. If new headless is accepted, the policy needs a short list of
switches that Chromium may add, each with its exact value, and refuses everything else. Whether that is stable enough has to be seen on Chrome stable and
its beta and canary versions, in round B. They were outside the approved downloads. *Result: section 9.3. Google Chrome does not show its additions in `/proc`.*

### 8.5 No usable browser
| Case | Behaviour |
|---|---|
| No browser | message in 0.5 s, with what to install |
| Google Chrome present | named as proprietary; used only after an explicit yes. Enter alone, or no terminal, does not select it |
| Port in use | clear message |

To correct before a release: after a refusal the message still recommends installing Chrome; networks of virtual machines are offered as if the old
computer could be there; the server's log lines disturb the short dialogue.

### 8.6 Dependencies and licences (E7)
- The five files match the hashes that their publishers state. The archive contains the project's own files only.
- **Playwright 1.65.3 contains Node.js 26.14.0;** 26.15.0 of 9 December 2026 corrects security defects in TLS, HTTPS, HTTP, HTTP/2, `crypto`, `net`, `fs` and the
  permission model. The driver had no network socket in any of the measured runs and talks to the server and to Chromium through pipes. No exposure was found,
  but the individual defects were not examined (done in round B, 9.4). The versions should be renewed before a release.
- Pillow 13.0.0: as in E7 above, no change.
- **Requirements of the files:** a processor with x86-64-v2 (about 2009 or later), because of NumPy; glibc 2.28; `libstdc++`, `libgcc_s` and `libz` of the system.
  The launcher should check the processor and name the reason.
- Licence texts of all five are inside the installed directory.

### 8.7 For the decision
| Question | State after round A |
|---|---|
| Portable directory | feasible; nothing found that speaks against it |
| System's Python for the first start | not needed |
| New headless | promising; decision after Chrome stable, beta and canary |
| Google Chrome, Ubuntu 24.04, start from the desktop, a person without knowledge of the steps | open: round B |

## 9. Results of round B (2026-12-23)
A new virtual machine: Ubuntu 24.04.5 desktop in its minimal selection from Ubuntu's signed installation image (not the cloud image of section 5), 2 virtual CPUs, 4 GiB of memory, dynamic disk
of 30 GiB (about 10 used). No development tools and no curl, pip or Xvfb. Google Chrome stable 159.0.8154.112 from Google's signed archive: exactly the
present floor of major 159. No floor was changed in any run. All pages were local. The prototypes are not production code.

**In short**
- **The first start works on an ordinary Ubuntu 24.04 desktop** with one added package, Google Chrome: 30 s from the start command to the address,
  downloads and two answers included.
- **New headless on Chrome passes every boundary check** and the suite, and draws the same pixels as headed. Its switches follow one fixed pattern
  in versions 159, 161 and 162: the condition of section 4 is met.
- **The headed backend does not work on Ubuntu 24.04,** even after the administrator's step: the system's `libxcb` 1.15 is too old for the server's private
  display address.
- **The real first start found two defects** that round A had missed, both corrected in the prototype (9.2).
- **Chrome needs three things before it can be offered:** its update state read from its archive's lists, a watch on managed policies during a session, and a
  decision on Widevine (9.6).

### 9.1 First start (E5, E6)
| Stage, final prototype | Time since the start command |
|---|---|
| Five files downloaded and checked, 111 MB | 2.9 s |
| Installed | 9.1 s |
| First question | 9.5 s |
| Server listens, after two typed answers and the qualification | 29.7 s |

- **Actions:** unpack, start, allow Chrome, allow the network: four. Installing Chrome is not counted.
- The account's packets went only to GitHub's and PyPI's download servers and the system's name service. A second start and a session sent none outside.
- Later starts take 5.5 to 5.7 s.
- Measured with the version before the review's corrections (9.5): without internet but with the local network 5.6 s; the first start after the first reboot
  made one new qualification, after a second reboot none was needed (6.4 s); a test session (load, reload, back, refused private and public
  addresses) had 159 frames and no protocol problem.
- **Messages seen and correct:** no browser (before any download), Chrome declined, no terminal, no network, a file that others can write, a changed file. Still to
  tidy: one technical line of the server appears after the address.
- **Independent human usability testing was not done.** It is a later validation item, on the finished release candidate; the limits of E6 apply to it.

**Where it was started from**
| Start | Result |
|---|---|
| Desktop's terminal; SSH | works |
| Entry in the applications menu, made by hand | works. Closing the window ends the server and leaves no process and no temporary directory |
| Opening the launcher in the file manager | nothing visible happens: the system assigns shell scripts to an editor. "Run as a Program" in the context menu was not tried |

For somebody who does not use a terminal, a menu entry is therefore more than comfort. Section 7 lists it as optional; it should move to the essential part.

### 9.2 Integrity and qualification (E1 repeated on the real installation)
- **Defect 1, corrected:** the qualification's child process ran without `-B` and wrote bytecode caches into the bundled Python. The key and the file list then saw
  changes, and the first start was refused. Round A had missed it, because its copies already had the caches.
- **Defect 2, corrected:** Google Chrome does not show in `/proc` the switches that it adds. A fixed list with these switches refused it (9.3).
- Eight changes were each refused by file name: standard library, `libpython`, Pillow, Node.js, a server file, an added module, an added `.pth` file, a removed package.
- Moving the directory, also to a path with a space and an accent, or changing permissions causes one new qualification (14 s), and the next start none.
- **After the security review** (9.5) the launcher also refuses a changed start script or lock file, a directory or file that others can write, and a `runtime` that is a
  link. It ignores wheels that the lock file does not name, and installs again when the runtime belongs to another lock file. These cases were run on the development
  host, with dash and bash. The eight changes and the moves above were repeated in the virtual machine with the final version.

### 9.3 Chrome and new headless (E3, E4)
**Switches that the browser adds,** read through the protocol call `SystemInfo.getInfo`, which shows them for all builds:

| Version | Added |
|---|---|
| Chrome 159 stable, 161 beta, 162 unstable | `--noerrdialogs`, `--ozone-platform=headless`, `--ozone-override-screen-size=800,600` |
| Chrome for Testing 159, Chromium 156 (round A) | the same, and `--use-angle=swiftshader-webgl` on 156 |

All of them have the two markers `--flag-switches-begin` and `--flag-switches-end` with nothing between them. The rule in the prototype: these four switches, each at
most once and with this value only; anything else is refused; markers adjacent; no child process with a switch that turns a sandbox off. Beta and unstable
passed the complete check without a change to the rule or the floors.

**New headless against headed,** Chrome stable, three runs each:

| | New headless | Headed, with its X server |
|---|---|---|
| Start, ms | 1104–1161 | 1219–1262 |
| Private memory, MiB | 277–285 | 304–305 |
| Processes | 12 | 15 |
| Pixels and positions, 67 local pages that are stable in both | identical | identical |
| Browser's name in requests | `HeadlessChrome` | `Chrome` |
| Added system packages on Ubuntu 24.04 | none | Xvfb; bubblewrap's profile by an administrator; a newer `libxcb` or another display address |

The saving in memory and time is small, about 7 to 9%. The gain is that nothing has to be installed or changed by an administrator. The name is the
same as with today's headless shell; some sites treat it differently, and the server does not hide it.

**Suites,** 669 tests of the release plus three new ones for the launch rule:

| Backend, Chrome stable | Result |
|---|---|
| New headless, version before the review's corrections | 669 tests, 16 skipped, no failure |
| New headless, final version | 672 tests, 16 skipped, no failure |
| Headed, final version with the display workaround below | 672 tests, 16 skipped, three failures |

- Two of the headed failures are tests of the display rule that the workaround changes. The third, `test_continuous_change` of the frame recovery, is a matter of time
  limits: it failed in 2 of 4 runs headed and in none of 6 headless. When it fails, the regions of a changing frame are left out, which is the safe result. The
  probable cause is the slower headed capture on this small machine; it was not examined further.
- Of the 16 skipped tests, 9 are about Playwright's own build, 6 start a real X server only by explicit request, and 1 needs a distribution's Chromium.

**Headed on Ubuntu 24.04, step by step**
The last line is a measurement only, **not a supported configuration** (D-245).

| Prepared | Result |
|---|---|
| Nothing | refused: Xvfb missing |
| Xvfb | refused: AppArmor stops bubblewrap |
| and Ubuntu's own profile `bwrap-userns-restrict`, activated by an administrator | the X server runs; Chrome cannot reach it, because `libxcb` 1.15 does not accept a socket's path as the display. It works with 1.17 |
| and, for the measurement only, a display number through a link in the shared directory | passes every check |

This also concerns the headed backend of the present releases on Ubuntu 24.04; its documentation does not name the condition.

**Chrome's own requests,** 30 minutes with an empty page and 30 with a local page, at the same time: each browser asked for one address only, `www.gstatic.com`, nine
times, first after about 9 s. The guard refused all of them. In this time, with a suite running as well, the account sent no packet outside and asked for no name.
In real use the guard would allow this address; what Chrome asks for after an answer was not measured.

**Package data.** Google's lists give version, origin (`Google LLC`), suite and a signed, daily date, so D-241's limits can be applied. The server does not yet read
them: it expects a security suite. **Ubuntu's automatic updates do not include Chrome:** the lists are refreshed, but the user has to install the update.

### 9.4 Node.js
None of the 17 defects corrected in 26.15.0 (9 December 2026) can be reached in the way the server uses the driver: it opens no socket, and the affected functions are
not called. This is a reading of code and documentation, supported by the socket check, not a test of attacks. Playwright for Python 1.66.1 contains Node.js
26.15.1. The versions are to be renewed before the release.

### 9.5 Independent security review
No critical finding; two high, seven medium, eight low. **Result: the approach may go on to production planning, with conditions.**

| Condition for a release | State in the prototype |
|---|---|
| Only the chosen private network can connect; the dialogue says what that means | done; clients from two other addresses were refused |
| Chrome's update state is read and limited; both floors of D-243 | **open** |
| Only verified files are installed; the runtime belongs to its lock file | done, tested |
| The launch rule reads the browser's own line; child processes are checked | done, tested |
| Widevine's exception holds for Chrome's own path only | done, tested |
| No managed policies | at the start: done, tested. During a session: **open,** see below |
| The directory belongs to the user, and others cannot write to it | done, tested |
| Clean environment from the launcher's first line; launcher and start code in the lists | done, tested |

**Managed policies, measured.** A policy file that sets a direct connection, written while Chrome runs, takes effect after 5.1 to 5.2 s (two runs). From then on pages reach
addresses past the network guard. Only an administrator can write that file, but a managed computer receives such files from its organisation. A present file is refused at the
start, by the new check and by the guard's own test. For a running session the server has to look for new policies at least every second and end the
browser; Chromium's directory needs the same.

**Incident.** One test script ran the launcher with the tester's real home directory, against the rule of section 1. The launcher wrote one small file with its choice of browser
there. The file was recognised by its time and content and removed; nothing else was touched. Causes and corrections: `PORTABLE-PLAN.md`, section 8.

### 9.6 For the decision
| Question | State after round B |
|---|---|
| Portable directory | works on a new desktop; ready for production planning |
| New headless | conditions met on Chrome 159, 161 and 162. On Ubuntu 24.04 it is the only backend that works |
| Google Chrome | technically suitable. Open work: update state, policies during a session |
| Widevine in Chrome | a page can load it and obtain a licence request. It ran inside Chrome's sandbox, without a network of its own. Decided: accepted, sessions are not ended for it (D-246) |
| Not covered | a person who does not know the steps; real websites; an old computer as the client; a text login and an editor's terminal as starting points |

## 10. Results of stage 0 (2026-12-23)
Authorized: the plan's stage 0 (`PORTABLE-PLAN.md`, section 6). Same virtual machine as round B, network closed, own test pages only. Ubuntu 24.04, kernel 7.0.0-56, Google Chrome
159.0.8154.112 in new headless mode, the trial server of round B. Prototypes only; the server in this repository is unchanged.

**Before anything ran:** every host command that ran server code or reached the virtual machine saw the tester's real home directory mounted read-only by the kernel, and had a home of its own.
Attempts to write to the real home were made and failed. The places where the server writes in a home directory were the same before and after.

### 10.1 Protected content
| Check | Result |
|---|---|
| Switched off through Chrome's settings page before the client's page exists | 20 of 20 starts, 0.43 s each |
| Page, cross-site frame, popup, after a cross-site navigation | "not supported" in 20 of 20; Clear Key still works |
| Boundary checks, session | passed; the session went on in 20 of 20 |
| The setting cannot be applied (simulated) | the page gets the module as before, the session goes on; the prototype waited 5 s before it gave up |

### 10.2 Policies that arrive at run time
A page tried a direct connection every 5 ms; a separate process counted what arrived. Times are after the event that triggers the load.

| Situation | No watch: first connection | Look once per second | Notification and look |
|---|---|---|---|
| New file, empty directory | 5.0 s (4 runs) | 0 in 8 runs | 0 in 8 runs |
| File present while Chrome started, removed, put back with the same date | **2–6 ms** (10 runs) | connections in **20 of 20**, up to 178 | 0 in 20 runs |
| The same, four busy processes on two processors | not measured | **10 of 10**, up to 166 | **2 of 15**, one connection each |
| Put, removed, put back during the session | 3 ms (1 run) | not measured | 0 in 5 runs |
| New file, clock set forward by 6 s, second file | under 10 ms (2 runs) | **4 of 6**, up to 95 | 0 in 6 runs |
| "Reload policies" on Chrome's own page | 9 ms (2 runs) | not measured | not measured |
| Directories created during the session | not measured | not measured | 0 in 5 runs |
| A file system mounted over the directory | not measured | not measured | 0 in 5 runs; seen by the look only, after 0.4–1.0 s |
| Server stopped for 3 s, file put back with the same date | not measured | not measured | **about 600 in each of 4 runs** |

Noticing took 0 to 5 ms with notification and up to 0.93 s with the look; ending the processes took 5 to 40 ms. After that no connection arrived later than 1 ms.
**The 5 seconds are conditional and no security boundary; the watch is a race that is usually won.** The source of the loader is the same in Chrome 161 and 162. Sleep was not tested.

### 10.3 Landlock
The kernel offers interface version 8: TCP rules, no UDP rules. Results and limits: `PORTABLE-PLAN.md`, 3.4. With the rule and a policy that switches the proxy off, a page's request to another
port failed; the same request arrived without the rule. Requests to another address on the guard's port, and UDP after a policy had lifted the WebRTC rule, arrived in both cases.
The source of kernel 7.0 had suggested that TCP Fast Open gets around the rule. The test showed that this kernel refuses it.

**Suites with both prototypes** (protected content off, Landlock on): 12 of the 49 test modules, chosen for browser, guard, sandbox and qualification. 211 tests, 10 skipped, **one failure**, explained in 10.5.
The other modules were not run with the prototypes.

### 10.4 The browser's sockets
Readable for all 11 processes, about 8 ms per look, no false alarm in normal use. A connection held open was found after 0.2 s. Of 140 short connections none was seen, at 4 looks per second and at one. Not
used further.

### 10.5 The unresolved failure of `test_continuous_change`: cause found
The test failed here once with new headless, with the same message as with headed in round B. So it is not tied to headed, as section 9 supposed. It passed in the other 6 runs of this stage, on the unmodified
trial tree and on the one with the prototypes.

**Cause: a small defect in the present server's frame recovery (D-229).** While one frame keeps changing, `frame_settle` in `worker.py` reads the frames every 100 ms until a last capture would no longer fit. It checks this
*before* a reading, and its caller checks again *after* it. If the reading takes longer than the time left over, the last capture is dropped, and the regions of the frame that did hold still are missing.

| Reading time | Last capture dropped (real method, simulated clock, 4,000 rounds each) | With the reading time reserved in the first check |
|---|---|---|
| 5 ms | 5 % | 0.4 % |
| 10 ms (measured in the virtual machine) | 9 % | 0.4 % |
| 20 ms | 20 % | 1.3 % |
| 40 ms | 40 % | 2.9 % |

Effect for a user: rarely, after a click on a page with one frame that never holds still, links in another frame do not react until the next capture. No boundary is affected. Correction: proposed for stage 1.
