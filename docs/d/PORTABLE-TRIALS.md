# Portable server, stage 1: experiments

Status: plan for review (D-241 to D-244, 2026-12-23). Nothing here has been built, downloaded or created. Round B needs
a virtual machine, which has its own approval.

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
| Who adds those switches is disputed: they are not in the driver's files, but in Chromium's program | file search, 2026-12-23 |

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
