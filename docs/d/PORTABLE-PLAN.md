# Portable Linux server: plan for the first release

Status, 2026-12-24: stage 0 is accepted; **stage 1 is done and waits for review** (section 6.1). Nothing of stages 2 to 5 is implemented. It builds on D-241 to D-255 and on the
measurements in `PORTABLE-TRIALS.md` (stage 0: its section 10). Each stage in section 6 needs its own approval.

**Aim.** A person with an ordinary Ubuntu or Debian desktop unpacks one small archive, starts it, and reads the address to type into the old computer.

**In short**
- **Six stages.** Stage 0 answered the open questions by small experiments. Stages 1 to 4 build. Stage 5 validates and releases.
- **Protected content:** the server switches it off in the temporary profile through Chrome's own setting (20 of 20 starts), and goes on normally where that fails. No
  session ends because of it.
- **Administrative policies:** the server never changes or hides them. It refuses a browser that has any, and ends a session when one arrives. Chrome's
  wait of 5 s before it applies a new file is conditional and protects nothing by itself; a short exposure remains (3.3).
- **No expiry:** an old server release warns from six months on, but never stops working because of its age (D-248, D-253).
- **Effort still ahead:** 22 to 35 human engineer-days, or about 5 to 7 hours of AI-assisted work plus 2 to 3.5 hours of the operator's time (section 9).

## 1. What the first release contains
| In | Out, later |
|---|---|
| x86-64, Ubuntu 24.04 and Debian 13 as tested systems | other distributions: may work, stated as untested |
| Small archive; first start downloads five files | complete archive for use without a network |
| New headless (preferred), headless shell, headed (as today) | headed on Ubuntu 24.04 (section 8) |
| Chromium package; Google Chrome if the user chooses it | other browsers; Snap and Flatpak browsers |
| Personal mode, one session, private IPv4 network | managed mode, system service, remembered networks |
| Menu entry on request, uninstall command | start with the computer, notice of new versions |

## 2. Protected content (Widevine) in Google Chrome
### 2.1 What the levels mean
| Level | What happens | Boundary violation? | The server's reaction |
|---|---|---|---|
| Module present | Chrome's package contains the files | no | reported by `check_browser.py` |
| Module loaded into memory | Chrome loads it into its processes at every start, before any page (measured in round B; the source gives the reason: the later sandbox) | no | none. A rule on this would end every session |
| A page asks for it | the page calls `requestMediaKeySystemAccess` | no | the page gets the browser's normal answer |
| Module in use | Chrome starts a separate process for it (`CdmServiceBroker`) | no, as long as that process is sandboxed | one log line per session, without the address of the page |
| Protected playback | the page plays with a licence | no | the video's place shows a placeholder (2.3) |
| **Violation** | a child process without its sandbox, a connection around the network guard, code from an unknown file | **yes** | the session ends, as for any other process |

### 2.2 Ways to turn it off, checked in the source of Chrome 159.0.8154.112
Chrome has one preference for this, `webkit.webprefs.encrypted_media_enabled`. It is the one that Chrome's own settings page may change. If it is off, a page
gets the answer "not supported" for every system except Clear Key, which needs no module.

| Way | Finding | Plan |
|---|---|---|
| **A. Chrome's settings page,** opened once in the new temporary profile, before any page of the client | reaches exactly this preference. Driving that page is not a documented interface | **works: chosen (D-249)** |
| B. Response header `Permissions-Policy: encrypted-media=()` added through the browser protocol | a web standard; Chrome checks it before anything else. Every document's response would have to pass through the server | not needed |
| C. Preferences file in a prepared profile | the driver creates the profile itself and refuses another one, except in a mode that replaces the present isolated contexts | not for this release |
| D. Command-line switch | Chrome's list that connects switches with preferences has none | not possible |
| E. Extension interface `protectedContentEnabled`; permission in the browser protocol | Windows and ChromeOS only; the content setting behind them does not exist on Linux | not possible |
| F. Preferences or policy files in Chrome's system directories | belong to the administrator and to Chrome's package | excluded |
| G. Hiding the module's directory | changes what Chrome's package installed; needs namespaces that Ubuntu 24.04 restricts | excluded |

Stage 0 measured that the isolated contexts take the setting over, whether it changes before or after they are created. In 161 and 162 the same preference is present in the
source; it was not run there.

### 2.3 Proposed policy
1. SplitWeb does not distribute, download, install or need Widevine. The switch `--disable-component-update` stays, so that Chrome does not fetch it for the server either.
2. Protected content is **off by default** for Chrome, set at each browser start before the first page (about 0.4 s). The qualification reports whether it is really off.
3. If the setting cannot be applied, the browser works as usual, with a log line. That is not a refusal, because this is not a security boundary. The wait for the settings
   page is limited to 2 s; the prototype's 5 s were noticeable.
4. **A session is never ended because a page loads or uses the module.**
5. A video that has media keys attached becomes a placeholder, and **its area is kept out of every bitmap** (D-255): images, half-page bitmaps, frame bitmaps, backgrounds, refreshes.
   Otherwise its decrypted picture could be sent unencrypted over the local network. Whether Chrome gives out such pictures at all was not tested. Design:
   - one place: the area is painted over in the decoded screenshot, before any part is cut out of it. A capture path added later is then covered as well;
   - videos are looked for in every frame and in open shadow trees; the state is read before and after the screenshot, and a screenshot with a change in between is discarded;
   - a frame that cannot be examined counts as protected, only if the setting of point 2 could not be applied; closed shadow trees need the browser protocol instead of a script;
   - to examine in stage 2: fullscreen, transformed and clipped videos, picture-in-picture, and copies drawn into a canvas or by `captureStream`.
6. The check for sandboxed child processes covers the module's process too. Today the check covers renderers only.

### 2.4 Remaining risks, for the documentation
- A closed-source component processes data from web pages. A defect in it can be attacked like a defect in Chrome itself. In round B its process had a system-call filter
  and its own user, process and network namespaces.
- Turning it off removes the interface for pages, not the code from memory.
- A renderer that is already under an attacker's control might ignore the setting. This is a reading of the source.
- A page can tell that protected content is missing; this helps to recognise the browser. Paid video services will not play.

## 3. Administrative policies
### 3.1 What exists, and what can go wrong
| Source on Linux | When Chrome reads it |
|---|---|
| `managed/` and `recommended/` under `/etc/opt/chrome/policies` (Chrome) or `/etc/chromium/policies` (Chromium) | at start; after a change; every 15 minutes |
| Enrolment token under `enrollment/`; then policies from the organisation's cloud | the token at start only; the cloud's policies at any time |

Only an administrator can write these files. Some policies are incompatible with the network guard or with the server: the proxy, WebRTC's network rules, forced extensions (they
load in spite of `--disable-extensions`), and a ban on remote debugging. All of these except the enrolment token take effect while Chrome runs.

### 3.2 Design
**Principle (D-247, D-250):** the server never changes, hides or outvotes a policy. It uses the browser as it is configured, or not at all.

| Moment | Behaviour |
|---|---|
| Before the start | the watch begins first; then any file in the three directories refuses the browser, with a message that names the directory and says that this computer's browser is managed |
| Between the start and the first page | the same check again, and any event that the watch saw since. A file that existed only while Chrome started is thereby noticed: Chrome remembers its date, and would accept it later without waiting |
| During a session | kernel notification (inotify) on the three directories and those above them, **and** a look once per second. Notification does not see a file system mounted over the directory; the look does |
| At the first change | the browser's processes are ended at once, by the watching thread itself; only then the client gets the protocol's existing fatal `ERROR` with the reason |
| New sessions | refused with the same message, until the files are gone. The qualification's key already contains these directories |
| The watching thread stood still for more than 3 s | treated like a change: the browser ends |

- **No list of harmless policies in the first release.** The packages `chromium` and `chromium-common` of Debian 13 contain no policy file, and neither did Chrome's on
  Ubuntu. If users report harmless ones, a list by policy name follows; a name that is not on it refuses.
- Text on a page that was not sent is lost when a session ends this way. The message says so.
- After its browser was killed, closing a session took the trial several seconds. Stage 2 finds out why, and the client's message does not wait for it.
- Message: `This computer's Google Chrome is managed by an administrator (files in /etc/opt/chrome/policies). Splitweb does not change such settings and cannot use this
  browser. A Chromium package has its own directory; or ask the administrator.`

### 3.3 Remaining exposure
**Chrome's 5 seconds are not a security boundary.** An earlier version of this section counted on them as a reserve; that was wrong. `AsyncPolicyLoader::Reload` waits only if the call is
not forced **and** the newest file date differs from the last one it saw, or was first seen less than 5 s ago by the clock on the wall. Otherwise it loads at once.

| Situation (measured in stage 0, without any watch) | First direct connection |
|---|---|
| New file, empty directories | 5.0 s after the file |
| File there while Chrome started, removed, put back with the same date | 2 to 6 ms |
| The same during a session: put, removed, put back after 5 s | 3 ms |
| New file, then the clock set forward by 6 s, then any second file event | under 10 ms after that event |
| Forced: "reload policies" on Chrome's own page, which web pages cannot reach | 9 ms |

An enrolled browser also gets policies from the organisation's cloud without any wait; the enrolment token excludes it at the start.

**With a watch,** the exposure is the time to notice plus the time to end the processes (5 to 40 ms). A test page tried a direct connection every 5 ms:

| Watch | Unfavourable case (same date) | Clock set forward | Ordinary new file |
|---|---|---|---|
| Look once per second | **connections in 30 of 30 runs,** up to 178 in one; exposed for up to 0.9 s | in 4 of 6 runs | none in 8 |
| Notification and look | none in 20 runs; under full load **one connection each in 2 of 15** | none in 6 | none in 8 |
| Notification and look, server standing still for 3 s | **about 600 connections** in each of 4 runs | not tested | not tested |

What remains, and belongs in the documentation:
- **It is a race.** Notification makes it short, a busy computer makes it longer, and a stopped server makes it unlimited until it runs again.
- **What a web page could do meanwhile:** reach the local network and this computer directly, if the policy lifts the proxy. A page cannot cause such a policy.
- **Who can:** only an administrator can write the files. It is an accident or a management system, not an attack by a web page; an attacker with administrator rights needs no policy.
- A look alone also misses a file that comes and goes within a second.
- Sleep of the computer was not tested. The clock on the wall jumps on waking, as in the third situation.

### 3.4 Containment that does not depend on the policy
**Landlock, tested on Ubuntu 24.04 with kernel 7.0: interface version (ABI) 8.** Upstream, TCP rules exist since version 4 (Linux 6.7), rules for Unix socket files since 9, for UDP since 10;
the current development kernel has 12. A small start program restricts itself to the guard's port and then becomes Chrome. AppArmor's `chrome` label, the sandbox and all checks at the
start continued to work.

| Attempt from inside | Result |
|---|---|
| TCP to another port, also with a policy that switches the proxy off | **refused** |
| Opening a TCP port; TCP Fast Open; abstract Unix sockets | refused |
| **TCP to another address, on the guard's port number** | **gets through:** rules know ports, not addresses |
| **UDP** | **gets through;** in Chrome too, when a policy also lifts the WebRTC rule |
| **Multipath TCP** to any port | **gets through;** Chrome was not seen to use it, but code in it could |
| **A helper outside, reached by a Unix socket file** (name service, desktop services) | **gets through** |

| Option | Judgement |
|---|---|
| **Landlock** | **defence in depth, no containment.** It stops the ordinary consequence of a lost proxy, also while the server stands still. It does not stop hostile code. **Accepted (D-254):** in the first release where the kernel has version 4 or later, asked at run time, never a condition; the log names the version and what is applied. Nothing else is relaxed because of it |
| Reading the browser's sockets | **dropped.** Readable, about 8 ms per look; found a connection held open after 0.2 s, but none of 140 short ones |
| Network namespace without a way out; firewall rules; systemd's address filter | the real containment. They need an administrator's step on Ubuntu 24.04: managed mode (D-239) |

UDP rules can be added where the kernel has version 10; no such kernel was tested.

## 4. Updates of Google Chrome, and the two floors
### 4.1 Update state from the package lists
A new profile `chrome` for systems with dpkg, next to `debian` and `generic`:

| Item | Rule |
|---|---|
| Owner | `/opt/google/chrome/chrome` belongs to the package `google-chrome-stable`; its version equals the version that the browser reports |
| Lists | only an index that says `Origin: Google LLC`, `Label: Google`, `Suite: stable`, `Codename: stable`; its signed date is recorded as today (D-237) |
| Known update not installed | warning at once, refusal 7 days after it was first seen (D-241) |
| Lists not refreshed | warning from 7 days on, whatever their age (D-253) |
| Lists missing or the source switched off | warning at each start, with the reason and the remedy (D-248). An upgrade of Ubuntu switches such sources off |
| An update that was known before | stays known, with its first date, through missing or older lists, restarts and changes of the clock, until the installed version includes it (D-253) |

- `sysbrowser.py` today expects the codename `<release>-security` and the distribution's suites. Both become data of the profile. Debian's rules do not change.
- **The message matters:** Ubuntu refreshes the lists daily but does not install Chrome's updates by itself. The warning therefore names the command and the graphical way.
- Beta and unstable come from the same source; only `google-chrome-stable` counts.

### 4.2 Security floor and recommended floor (D-243)
| Data per major | Meaning |
|---|---|
| security floor, reason, date | below it: refused, always |
| recommended floor, date | below it: warning for 7 days from the date in the data, then refused |
| single rejected versions | refused, always |

- `launch_policy.py` holds the data in one table with a test of its form: the recommended floor is never below the security floor, and every entry has a date and a reason.
- A failed boundary check, or a major without support, never gets a grace period.
- The dates work in an old copy too. The time is compared with the recorded clock, as for the package lists.
- **No expiry of the server (D-248).** An old copy knows only the floors that it was published with. It says so, and goes on working:
  `This Splitweb release is N months old. It may not know about recent browser problems. Look for a newer release, and keep the browser updated.` From 6 months on, at the start and in the log; there
  is no request over the network.
- The messages keep apart: an old server release, nothing known about updates, a known update not installed, a browser that is refused. Only the last two stop anything.
- **What can still end the use of an old release:** a later browser that no longer works with the old driver, or starts with switches that the launch check does not know. That is a failed
  check, not an age limit, and the message says that a newer Splitweb is needed for this browser. Browsers that change slowly, such as Debian's Chromium, delay this.
- Each raised floor is a change of data and tests, about 15 minutes of work, and a small release. There is no duty to do this at intervals.

## 5. The portable server
### 5.1 First start and integrity
The prototype of rounds A and B is the template; it is written again, with tests, not copied.

- **Launcher** (shell, at most 200 lines): clean environment, checks of owner and permissions, the archive's own file list, five downloads by hash from `lock.txt`, installation in one
  step, check of the installed files at each start. The runtime belongs to exactly one `lock.txt`.
- **The start program moves into `server/`,** so that the qualification's key covers it. Leftovers of the trial are removed: the dependence on the tests' directory, and the variable that
  starts any file.
- **Archive:** built by a script from a tagged commit, the same bytes each time, only the project's files, SHA-256 published on the release page. The lists inside find damage; they do
  not stop somebody who can write to the directory.
- **New version:** unpacked into a new directory; the choice of browser is kept in the state directory. Unpacking over an old one is noticed through `lock.txt`.

### 5.2 Qualification
- The key covers the whole bundled Python. The child process runs with `-B`, like the server.
- **New headless is the third backend,** `headless`: the four switches that Chrome may add, each with its exact value; the command line read from the browser itself; every child
  process checked for switches that turn a sandbox off.
- The exception for Widevine holds for Google Chrome's own path only.
- **Playwright 1.66.1 first.** It brings Node.js 26.15.1, and new pinned test builds of 161.0.8219.4. The list of switches is reviewed again before anything else is built on it.

### 5.3 Choice of the browser
Order in which browsers are offered: the distribution's Chromium with new headless; its headless shell; Google Chrome with new headless. Headed only through the configuration file.

- **The user always chooses,** also when only one is found. For Chromium, Enter means yes. For Google Chrome, Enter means no, and the text names it as proprietary (D-242).
- The choice is stored. **If the chosen browser is missing or refused, the server says so and stops.** It never takes another one on its own; a new choice is one command:
  `splitweb --choose-browser`.
- A Snap or Flatpak browser is named, with the reason why it cannot be used.

### 5.4 Network and connection instructions
- Asked at **every** start. Only private IPv4 networks of real network cards, shown as "Wi-Fi" or "cable" with the address. Only clients from the chosen network are accepted.
- Then the address and port in large, plain form, and two lines of help: what to enter in the client, and what to check when it cannot connect (same network, firewall on this computer).
- The text says that everybody on that network can use the browser and read what it shows. The server's technical log goes to a file only.

### 5.5 Menu entry
Opening the launcher in Ubuntu's file manager does nothing visible, so users without a terminal need this.

- Asked once, after the first successful start; also `splitweb --add-to-menu`. One file: `splitweb.desktop` in the user's applications directory, with `Terminal=true`.
- If the directory has moved, the next start notices the old path and offers to correct it. Paths with spaces and special characters are quoted by the desktop specification's rules.

### 5.6 Messages
Each message has three parts: what happened, that nothing was changed or what was, and the next step. The list, each with a test:

no browser; only a Snap; browser declined; Xvfb or bubblewrap missing (headed); browser too old; update outstanding; lists old or missing; managed browser; no network; port in use; already
running; no terminal; no space; not writable; writable by others; changed files; download failed; processor too old; wrong architecture; started as root; clock wrong.

### 5.7 Uninstalling
`splitweb --uninstall` shows what it will remove and asks: the menu entry, the state directory, the installed runtime and downloads. The user then deletes the directory itself. By hand:

| Remove | Contains |
|---|---|
| the unpacked directory | program, runtime, downloads |
| `~/.local/state/splitweb` | choice of browser, qualification, records of updates, log |
| `~/.local/share/applications/splitweb.desktop` | menu entry, if made |

Nothing else stays on the disk. Chrome or Chromium stays installed; the documentation says how to remove it.

## 6. Stages
Each stage ends with a report and waits for approval. The order puts first what could still change the design.

| Stage | Content | Done when |
|---|---|---|
| **0. Open questions: done, accepted** | protected content; policies that arrive at run time; Landlock with Chrome and AppArmor on Ubuntu 24.04; whether the browser's sockets can be read | results in `PORTABLE-TRIALS.md`, section 10 |
| **1. Driver: done,** waits for review | frame recovery's timing defect (D-251); Playwright 1.66.1, new pinned builds, review of the switches, licence records (D-252) | suites pass with shell and headed; the frame recovery's timing defect is corrected (section 8) |
| **2. Browser core** | first: the tests' own home directory (section 8); then modes, backend `headless`, profile `chrome`, floors, policy watch, qualification, child processes, protected content | tests of sections 2 to 4 pass; suites pass with all three backends; first security review |
| **3. Portable directory** | launcher, `lock.txt`, start program, choice of browser and network, allowed clients | all failure cases of rounds A and B pass with the new code; second security review |
| **4. Desktop and documents** | menu entry, messages, uninstalling, user's guide, archive script, licence records | the archive builds twice to the same bytes; the guide was followed word for word on a clean system |
| **5. Validation and release** | section 7; corrections; final security review; release texts | every criterion met or an exception accepted by the operator; the operator publishes |

**What can be cut first** if the release has to be smaller, in this order: Landlock (approved as optional, D-254; dropping it needs a decision); choosing among several networks (then: this computer's only one, or refusal);
the prepared correction of a moved menu entry. **Not to be cut:** integrity, policy watch, update state, floors, allowed clients, clear refusals.

### 6.1 Results of stage 1
- **Frame recovery (D-251).** The defect was real on pages too: under load the previous code failed 7 of 32 runs of the existing test, the corrected code none of 64. With readings up to the
  reserve of 0.1 s no capture is lost to a reading any more. A longer stall can still cost one, but only for that request.
- **Playwright 1.66.1 (D-252)** with Node.js 26.15.1 and pinned builds 161.0.8219.4. Two new launch arguments, both reviewed; one Chromium protection that the driver now switches off stays on.
- **Suites:** 676 tests on each of the two backends, 14 more than in the baseline taken the same day with the old driver. No test changed its outcome. The modules that need a system
  file's real owner ran in a second environment as well. Two qualification tests fail on this host, because its AppArmor profile names the old build; with that one answer replaced they pass.
- **Independent review:** two passes. One finding of medium severity in the first version of the frame recovery's correction (a slow reading could end the recovery early), corrected; the rest low.
- **Left for the operator:** where AppArmor restricts user namespaces, the profile needs the path of the new pinned build (`RUNNING.md` 5.2). Until then the qualification refuses the pinned build
  in a terminal with its own AppArmor label. Pinned builds serve local test pages only, so no user is affected.

## 7. Acceptance
### 7.1 Automatic
| Area | Criterion |
|---|---|
| Suites | no failure with new headless: Chrome on Ubuntu 24.04, Chromium on Debian 13; no failure with the shell and headed on their supported systems |
| Bootstrap | the 24 cases of round A and the cases of the round B review, dash and bash |
| Integrity | the eight changes of round B refused by name; no installed file changes during a start |
| Policy during a session | every situation of 3.3, 20 runs each, with a page that tries a direct connection all the time: the browser ends each time. Idle: no connection around the guard. Under load, after sleep and with the server stopped: the number is recorded and documented, with Landlock none to another TCP port |
| Protected content | off: page, cross-site frame and popup get "not supported". Setting not applied: a page loads the module and the session continues each time |
| Protected pixels | setting not applied, video of a known colour with media keys: the colour is in no bitmap sent, for the video itself, inside a same-origin, cross-origin and nested frame, behind text, in a half-page bitmap, after a refresh, and when the keys arrive during the capture. The rest of the page is complete. All backends |
| Old server release | with simulated dates of 6 months and of 10 years: a warning, and every function works |
| Updates and floors | each limit with simulated dates: one second before and after each; clock set back. Lists missing, old by any age, or source switched off: a warning. A recorded update survives each of these and a restart, and still refuses after 7 days |
| Landlock | with, without and with an older interface version (simulated): the same functions, and a report of what is applied |
| Browser choice | the chosen browser removed: refusal, no other browser starts |
| Uninstalling | the home directory is the same as before the first start |
| **Home directory of the tester** | unchanged by every suite and script (section 8) |

### 7.2 In real use
| Criterion | How |
|---|---|
| First start in at most five actions and 60 s on a clean desktop, later starts within 10 s | virtual machine; rounds measured 4 actions, 30 s and 5.6 s |
| The five reference sites (D-007) load, scroll and follow links for 30 minutes without a failure that the present server does not have | a physical old computer, with the operator |
| Chrome's own requests with the normal rules, for 30 minutes | recorded and documented; so far measured with local pages only |
| A person who does not know the steps reaches the connection address without the documentation | the validation that round B left open; one person, not involved in the project |
| Restart of the computer, changed network, update of Chrome between two starts | virtual machine |

### 7.3 Security review
Independent, with high effort, after stages 2, 3 and 5. No open finding of high or medium severity at release, unless the operator accepts it in writing. Fixed subjects: the conditions of
`PORTABLE-TRIALS.md` 9.5, the policy watch, the launcher, the allowed clients, and the guard's proxy port without authentication (known, low).

### 7.4 Licences
| Item | Obligation |
|---|---|
| Archive | the project's files only: MIT text and `THIRD_PARTY.md` included; checked against a list at each build |
| CPython build, Playwright with Node.js, NumPy, Pillow, greenlet | downloaded by the user from the publishers, not redistributed. `THIRD_PARTY.md` names version, licence, source and hash. Their licence texts stay in the installed directory |
| Google Chrome | operator-provided (D-242): not mirrored or downloaded by the program; its name only to identify it, no logo. Its terms license the AVC codec for personal use only; the guide mentions it. Terms read again on the release day |
| Widevine | part of the user's Chrome. Never distributed, downloaded or needed |
| Playwright's own browser builds | not used by the portable server. Open records B1 and B2 stay open and separate |
| A complete archive, later | would redistribute OpenSSL and others: a separate review before it |

`reuse lint` clean; no private data in the archive: paths, names and addresses are searched at each build.

## 8. Known defects and corrections carried into the plan
**Accidental write to a home directory.** One test script of round B ran the launcher with the tester's real home. The launcher wrote its choice of browser into
`~/.local/state/splitweb` there. It was found at once, identified as the test's own file by its time and content, and removed; no other file was touched. The cause: the rule "experiments get a temporary
home" existed as text only. Corrections:
- the trial script is retired: it is kept as a record and is not run again. Reading it again showed a second weakness: it empties its work directory without checking that one was given;
- **before any code that writes to a home directory** (first task of stage 2), the tests get a protection that does not depend on care: every suite and script has its own home and XDG
  directories, refuses to start if that home is the account's real one, also through a link, and fails if the real directories changed during the run;
- the new launcher tests are written in Python with a temporary directory of their own, instead of a shell script that deletes by variable;
- the launcher accepts `--state-dir`, so that no test needs the default place.

**Headed on Ubuntu 24.04 is not supported.** `libxcb` 1.15 does not accept the private display address. The workaround of round B (a display number in the shared directory) gives up the protection that
the private address was made for. **It served for one measurement and is not a supported configuration.** The server refuses to start there, as today; stage 4 states the condition (`libxcb` 1.17 known to
work) in `RUNNING.md` 5.9. A supported way would be a separate design.

**`test_frame_recovery.test_continuous_change`: corrected in stage 1 (D-251).** It had failed in 2 of 4 headed runs of round B and once with new headless: a small timing defect in the server's
frame recovery, not a matter of the backend (`PORTABLE-TRIALS.md`, 10.5). The time of a reading is now reserved before the reading, so the last capture is no longer lost to it. The test's
assertions are unchanged; tests with a simulated clock cover the whole range.

## 9. Effort
Measured so far: phases 0 to 2 of the system browser, 84 minutes for 3,475 lines of code and tests, with reviews. Round A: 25 minutes of work, 45 of tests (6.4 minutes per suite, three
modules in parallel). Round B: 50 minutes of work, 60 of tests (10 minutes per suite in the virtual machine), 20 of installation; about 90 minutes in all, because these overlap.

| Stage | Human engineer-days | Implementation (AI) | Automated tests | Independent review | External | Operator |
|---|---|---|---|---|---|---|
| 0 (done) | 2–3 estimated | 25 min measured | 25 min measured | none | under 5 min | approval |
| 1 (done) | 2–3 estimated | about 25 min measured | about 40 min measured, partly overlapping | 5 min measured, two passes | under 5 min | approval; AppArmor profile, 5 min |
| 2 | 8–13 | 60–95 min | 45–70 min | 10–15 min | none | approval |
| 3 | 5–8 | 40–60 min | 20–30 min | 10–15 min | 5–10 min | approval |
| 4 | 3–5 | 25–40 min | 10–15 min | none | none | 15–30 min: read the guide |
| 5 | 6–9 | 30–50 min | 90–120 min | 10–20 min | 30–45 min: Debian machine, downloads | 1.5–2.5 h: old computer, one outside person, release |
| **Stages 2 to 5** | **22–35** | **2.5–4 h** | **3–4 h** | **30–50 min** | **35–55 min** | **2–3.5 h** |

- **Elapsed AI-assisted time still ahead: about 5 to 7 hours,** because tests and work overlap as in round B. In calendar time the approvals decide.
- More than the 16 to 27 engineer-days estimated before round B. New since then: the driver's renewal, the policy watch, Chrome's update state, menu entry and uninstalling, protected content.
- Stage 0 took about 50 minutes in all, because its parts overlapped; the estimate was 40 to 65. Its results leave stage 2 unchanged in size: notification and the Landlock start program are
  added, the socket check and the server's expiry are dropped.
- Stage 1 took about 50 minutes in all; one suite takes 6 minutes with three modules at a time. Stage 2 grows by one to two engineer-days for keeping protected pixels out of all bitmaps (D-255).
- Least certain: corrections after the test with an outside person.
- Engineer-days are a judgement; no human team was measured. The minutes are extrapolated from the measurements above, uncertain by a factor of about two.

## 10. Decisions
**Made:** protected content off by default, never ending a session for it (D-249). Any administrative policy refuses the browser; the watch is no boundary (D-250). No expiry of the server (D-248).

Of 2026-12-24: in personal mode lists that are missing or old only warn, known updates and floors refuse (D-253). Landlock is an optional extra layer (D-254). An old release warns from
six months on (D-253). Protected video becomes a placeholder, and its pixels are kept out of all bitmaps (D-255).

| Before | Open question | Proposal |
|---|---|---|
| Stage 5 | A Debian 13 virtual machine for validation | decide after stage 3 |

## 11. Sources
Chromium source at the tag `159.0.8154.112`, read for facts; no code was taken: `components/policy/core/common/async_policy_loader.cc` (5 s and 15 min) and `config_dir_policy_loader.cc`;
`chrome/browser/policy/browser_dm_token_storage_linux.cc` and `chrome_browser_policy_connector.cc` (policy sources); `extensions/common/manifest.h` (forced extensions);
`chrome/common/pref_names.h`, `chrome/browser/renderer_preferences_util.cc`, `chrome/browser/extensions/api/settings_private/prefs_util.cc`,
`third_party/blink/renderer/platform/media/key_system_config_selector.cc` and `.../encryptedmedia/navigator_request_media_key_system_access.cc` (protected content);
`chrome/common/media/cdm_registration.cc` (loading before the sandbox). Linux documentation, `userspace-api/landlock.rst`, and
`security/landlock/net.c` and `syscalls.c`, for 6.7, 6.8, 6.17, 7.0 and the development version of 2026-12-23. Package contents of Debian 13. Playwright 1.66.1, `browsers.json`. Google
Chrome's additional terms, version of 30 September 2025.
