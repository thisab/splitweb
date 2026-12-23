# Portable Linux server: plan for the first release

Status, 2026-12-23: plan for review. Nothing here is implemented in the server. It builds on D-241 to D-247 and on the measurements in
`PORTABLE-TRIALS.md`. Each stage in section 6 needs its own approval.

**Aim.** A person with an ordinary Ubuntu or Debian desktop unpacks one small archive, starts it, and reads the address to type into the old computer.

**In short**
- **Six stages.** Stage 0 answers three open questions by small experiments. Stages 1 to 4 build. Stage 5 validates and releases.
- **Protected content:** Chrome has a setting for it, but no command-line switch and no policy. The plan tries to turn it off for the temporary profile, and accepts it
  where that fails. No session ends because of it.
- **Administrative policies:** the server never changes or hides them. It refuses a browser that has any, and ends a session when one arrives. Chrome waits
  5 s before it applies a new file; the server looks every second.
- **Effort:** 25 to 39 human engineer-days, or about 5 to 8 hours of AI-assisted work plus 2 to 3.5 hours of the operator's time (section 9).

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
| **A. Chrome's settings page,** opened once in the new temporary profile, before any page of the client | reaches exactly this preference. Driving that page is not a documented interface | **test first (stage 0)** |
| B. Response header `Permissions-Policy: encrypted-media=()` added through the browser protocol | a web standard; Chrome checks it before anything else. Every document's response would have to pass through the server | second choice |
| C. Preferences file in a prepared profile | the driver creates the profile itself and refuses another one, except in a mode that replaces the present isolated contexts | not for this release |
| D. Command-line switch | Chrome's list that connects switches with preferences has none | not possible |
| E. Extension interface `protectedContentEnabled`; permission in the browser protocol | Windows and ChromeOS only; the content setting behind them does not exist on Linux | not possible |
| F. Preferences or policy files in Chrome's system directories | belong to the administrator and to Chrome's package | excluded |
| G. Hiding the module's directory | changes what Chrome's package installed; needs namespaces that Ubuntu 24.04 restricts | excluded |

Not yet known: whether the isolated contexts that the server uses take over the setting. The source suggests it; stage 0 measures it.

### 2.3 Proposed policy
1. SplitWeb does not distribute, download, install or need Widevine. The switch `--disable-component-update` stays, so that Chrome does not fetch it for the server either.
2. If stage 0 succeeds, protected content is **off by default** for Chrome. The qualification reports whether it is really off. If a later Chrome version no longer
   accepts the setting, that is a log line, not a refusal: it is not a security boundary.
3. If stage 0 fails, it stays on and is documented.
4. **A session is never ended because a page loads or uses the module.**
5. A video that has media keys attached becomes a placeholder. Otherwise its decrypted picture could be sent unencrypted over the local network. Whether Chrome gives out
   such pictures at all was not tested.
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
**Principle (D-247):** the server never changes, hides or outvotes a policy. It uses the browser as it is configured, or not at all.

| Moment | Behaviour |
|---|---|
| Before the start | any file in the three directories: the browser is refused, with a message that names the directory and says that this computer's browser is managed |
| Right after the start, before the first page | the same check again: a file that arrived in between was read at the start |
| During a session | a separate thread looks once per second. At the first change it ends all of the browser's processes, then the client gets the protocol's existing fatal `ERROR` with the reason |
| New sessions | refused with the same message, until the files are gone. The qualification's key already contains these directories |
| The watching thread itself stops for more than 3 s | treated like a change: the browser ends |

- **No list of harmless policies in the first release.** The packages `chromium` and `chromium-common` of Debian 13 contain no policy file, and neither did Chrome's on
  Ubuntu. If users report harmless ones, a list by policy name follows; a name that is not on it refuses.
- Text on a page that was not sent is lost when a session ends this way. The message says so.
- Message: `This computer's Google Chrome is managed by an administrator (files in /etc/opt/chrome/policies). Splitweb does not change such settings and cannot use this
  browser. A Chromium package has its own directory; or ask the administrator.`

### 3.3 Remaining exposure
Chrome's source gives a fixed waiting time: it applies a changed file 5 s after it first noticed the change. Round B measured 5.1 to 5.2 s. The server needs at most
about 1 s to notice, and well under 1 s to end the browser. **About 3 s remain in reserve.**

| Case | Exposure |
|---|---|
| File arrives during a session, directories were empty | none expected; proven by the test in section 7 |
| File with an old date next to a newer one | Chrome may load it without waiting. Cannot happen, because the directories must be empty |
| Chrome does not notice the file by itself | later than 5 s, so no worse |
| Someone presses "reload policies" on Chrome's own page | immediate. Web pages cannot reach that page |
| Cloud policies | no waiting time. Excluded at the start, by the token |
| The whole computer sleeps between arrival and check | both waits continue afterwards; the reserve stays. To be tested |
| The server process is stopped or overloaded for more than 3 s | possible. The 3 s rule ends the browser as soon as the server runs again; pages may have made direct connections until then |

### 3.4 Containment that does not depend on the policy
| Option | Effect | Judgement |
|---|---|---|
| **Landlock,** set before the browser starts, without administrator rights | the kernel refuses every TCP connection except to the guard's port, whatever the browser believes | promising; stage 0 tests it |
| Socket check: once per second, does a browser process hold a connection to something other than the guard? | finds a bypass from any cause, but only afterwards | in the first release if stage 0 shows that the information is readable |
| Network namespace without a way out | the strongest | on Ubuntu 24.04 needs an administrator's step: managed mode (D-239) |
| Firewall rules, systemd's address filter | strong | need an administrator: managed mode |

Limits of Landlock: TCP from interface version 4 on, UDP only from version 10, so WebRTC's UDP stays with the browser's own switches; it knows ports, not addresses. Open
question: it needs `no_new_privs`, and it is not known whether Ubuntu's AppArmor profile, which Chrome's sandbox needs there, still takes effect then.
**If the test succeeds, it goes into the first release where the kernel supports it. It is an additional layer, not a condition:** D-241 does not require containment in personal mode.

## 4. Updates of Google Chrome, and the two floors
### 4.1 Update state from the package lists
A new profile `chrome` for systems with dpkg, next to `debian` and `generic`:

| Item | Rule |
|---|---|
| Owner | `/opt/google/chrome/chrome` belongs to the package `google-chrome-stable`; its version equals the version that the browser reports |
| Lists | only an index that says `Origin: Google LLC`, `Label: Google`, `Suite: stable`, `Codename: stable`; its signed date is recorded as today (D-237) |
| Known update not installed | warning at once, refusal 7 days after it was first seen (D-241) |
| Lists not refreshed | warning from 7 days, refusal from 30 (D-241) |
| Lists missing or the source switched off | refusal, with the reason. An upgrade of Ubuntu switches such sources off |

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
- **To decide:** profiles without package data (`generic`) know only the floors of their copy. Proposal: such a copy warns 30 days after its own build date and refuses after 60.
- Each raised floor is a change of data and tests, about 15 minutes of work, and a small release. How often the project wants to do that is an operating question: Chrome
  publishes corrections about weekly.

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
| **0. Open questions** (needs the virtual machine switched on) | protected content, ways A and B; Landlock with Chrome and AppArmor on Ubuntu 24.04; whether the browser's sockets can be read | three results, and the choices of 2.3 and 3.4 made |
| **1. Driver** | Playwright 1.66.1, new pinned builds, review of the switches, licence records | suites pass with shell and headed; `test_continuous_change` ran ten times (section 8) |
| **2. Browser core** | first: the tests' own home directory (section 8); then modes, backend `headless`, profile `chrome`, floors, policy watch, qualification, child processes, protected content | tests of sections 2 to 4 pass; suites pass with all three backends; first security review |
| **3. Portable directory** | launcher, `lock.txt`, start program, choice of browser and network, allowed clients | all failure cases of rounds A and B pass with the new code; second security review |
| **4. Desktop and documents** | menu entry, messages, uninstalling, user's guide, archive script, licence records | the archive builds twice to the same bytes; the guide was followed word for word on a clean system |
| **5. Validation and release** | section 7; corrections; final security review; release texts | every criterion met or an exception accepted by the operator; the operator publishes |

**What can be cut first** if the release has to be smaller, in this order: Landlock and the socket check; choosing among several networks (then: this computer's only one, or refusal);
the prepared correction of a moved menu entry. **Not to be cut:** integrity, policy watch, update state, floors, allowed clients, clear refusals.

## 7. Acceptance
### 7.1 Automatic
| Area | Criterion |
|---|---|
| Suites | no failure with new headless: Chrome on Ubuntu 24.04, Chromium on Debian 13; no failure with the shell and headed on their supported systems |
| Bootstrap | the 24 cases of round A and the cases of the round B review, dash and bash |
| Integrity | the eight changes of round B refused by name; no installed file changes during a start |
| Policy during a session | 20 runs, with a page that tries a direct connection all the time: the browser ends each time, **with no connection around the guard**; noticed within 2 s. The same under load, and after sleep |
| Protected content | a page asks for it, loads the module, tries to play: the session continues each time |
| Updates and floors | each limit with simulated dates: one second before and after 7 and 30 days; clock set back; lists missing; source switched off |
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

**Unresolved test failure.** `test_frame_recovery.test_continuous_change` failed in 2 of 4 headed runs with that workaround, and in none of 6 with new headless. The cause is not known; slower captures on the
small machine are a guess. It stays open. In stage 1 it runs ten times with headed on a supported system. If it fails there, the cause is found before the release; if not, it stays recorded as
seen only in the unsupported configuration.

## 9. Effort
Measured so far: phases 0 to 2 of the system browser, 84 minutes for 3,475 lines of code and tests, with reviews. Round A: 25 minutes of work, 45 of tests (6.4 minutes per suite, three
modules in parallel). Round B: 50 minutes of work, 60 of tests (10 minutes per suite in the virtual machine), 20 of installation; about 90 minutes in all, because these overlap.

| Stage | Human engineer-days | Implementation (AI) | Automated tests | Independent review | External | Operator |
|---|---|---|---|---|---|---|
| 0 | 2–3 | 20–30 min | 15–25 min | none | 5–10 min | approval |
| 1 | 2–3 | 15–30 min | 20–40 min | none | up to 5 min | approval |
| 2 | 7–11 | 50–80 min | 40–60 min | 10–15 min | none | approval |
| 3 | 5–8 | 40–60 min | 20–30 min | 10–15 min | 5–10 min | approval |
| 4 | 3–5 | 25–40 min | 10–15 min | none | none | 15–30 min: read the guide |
| 5 | 6–9 | 30–50 min | 90–120 min | 10–20 min | 30–45 min: Debian machine, downloads | 1.5–2.5 h: old computer, one outside person, release |
| **Together** | **25–39** | **3–5 h** | **3–5 h** | **30–50 min** | **40–70 min** | **2–3.5 h** |

- **Elapsed AI-assisted time: about 5 to 8 hours,** because tests and work overlap as in round B. In calendar time the approvals decide.
- More than the 16 to 27 engineer-days estimated before round B. New since then: the driver's renewal, the policy watch, Chrome's update state, menu entry and uninstalling, protected content.
- Least certain: stage 0, whose results can add or remove work in stage 2, and corrections after the test with an outside person.
- Engineer-days are a judgement; no human team was measured. The minutes are extrapolated from the measurements above, uncertain by a factor of about two.

## 10. Decisions needed
| Before | Question | Proposal |
|---|---|---|
| Stage 0 | Switch on the virtual machine for about an hour, with local pages only? | yes |
| Stage 2 | Protected content off by default, never ending a session for it, placeholder for protected video (2.3) | yes |
| Stage 2 | Any administrative policy refuses the browser; no list of harmless ones in the first release (3.2) | yes |
| Stage 2 | Age limit of a copy without package data: warning at 30 days, refusal at 60 (4.2) | yes |
| Stage 5 | A Debian 13 virtual machine for validation | decide after stage 3 |

## 11. Sources
Chromium source at the tag `159.0.8154.112`, read for facts; no code was taken: `components/policy/core/common/async_policy_loader.cc` (5 s and 15 min) and `config_dir_policy_loader.cc`;
`chrome/browser/policy/browser_dm_token_storage_linux.cc` and `chrome_browser_policy_connector.cc` (policy sources); `extensions/common/manifest.h` (forced extensions);
`chrome/common/pref_names.h`, `chrome/browser/renderer_preferences_util.cc`, `chrome/browser/extensions/api/settings_private/prefs_util.cc`,
`third_party/blink/renderer/platform/media/key_system_config_selector.cc` and `.../encryptedmedia/navigator_request_media_key_system_access.cc` (protected content);
`chrome/common/media/cdm_registration.cc` (loading before the sandbox). Linux documentation, `userspace-api/landlock.rst`. Package contents of Debian 13. Playwright 1.66.1, `browsers.json`. Google
Chrome's additional terms, version of 30 September 2025.
