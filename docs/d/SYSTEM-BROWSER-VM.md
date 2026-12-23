# System browser, phase 3: the Debian virtual machine

Status: plan (D-239, 2026-12-23). Nothing here has been created. Creating the machine, installing packages in it and the
network access that needs require their own approval. Architecture and criteria: `SYSTEM-BROWSER.md`.
Since D-241 this is a test platform of the project, never a requirement for users.

**Purpose.** Show on Debian's own packages, kernel and AppArmor what the development host cannot: that both backends
qualify, that the server suites pass, and what each browser asks for on its own. The service, the firewall of the final
deployment and updates in open sessions are phases 4 and 5.

## 1. The machine
| Item | Value | Reason |
|---|---|---|
| Hypervisor | KVM through libvirt's system instance | the guest's kernel and AppArmor are what is tested |
| System | Debian 13 amd64, minimal, no desktop | reference platform |
| Processors, memory | 2 virtual CPUs, 4 GiB, not preallocated | design requirement |
| Disk | 20 GiB qcow2, dynamically allocated, `discard=unmap` | 5 to 7 GiB expected in use (estimate) |
| Devices | virtio disk, network and random numbers; serial console | no graphics, sound, USB, clipboard, shared folder or guest agent |
| Start with the host | no | a test machine |

## 2. Limits on a host without swap
The guest's memory and page cache count fully against the host, so limits are checked before and during each run.

| Measure | Start only if | Stop work | Shut the guest down |
|---|---|---|---|
| Host memory available | 8 GiB | below 4 GiB: start no further suite | below 3 GiB for 30 s |
| Host memory pressure (`/proc/pressure/memory`, full, avg10) | below 1 | above 5 | above 10 for 30 s |
| Free space on the image's filesystem | 20 GiB | below 14 GiB | below 12 GiB |
| Image size | | above 12 GiB: trim, delete old snapshots | |

- The watcher runs on the host as an ordinary program, asks the guest to shut down, and ends the guest by force only when it
  has not stopped after 60 s and memory is below 1.5 GiB.
- While the guest runs: no other virtual machine and no server suite on the host.
- In the guest, suites run one module at a time in a scope with `MemoryMax=3G`, so that the guest fails first, not the host.
- At most three snapshots. Images are never put on a filesystem in memory.
- KSM and memory ballooning are not counted on.

## 3. Networks
Two states, never both. The guest has one network interface.

| State | Network | Allowed | When |
|---|---|---|---|
| **Closed** (normal) | isolated, no forwarding | SSH from the host to the guest, and its replies | all tests and measurements |
| **Installation** | separate NAT network | DNS to the network's own resolver, NTP, HTTP and HTTPS to public addresses; SSH from the host | installation and package updates only |

- An isolated network still reaches **the host itself**, with every service that listens on all its addresses. So both
  networks get a packet filter on the guest's interface, outside the guest's control: everything not in the table is
  refused, all private, link-local and multicast destinations included, IPv6 entirely.
- The isolated network gives a default route that leads to the filter. Without a route Chromium would consider itself offline,
  and its own requests would not show.
- The guest has a static address. The filter lets ARP between the host and the guest pass, and nothing else outside the table.
- The filter is checked from inside the guest before anything else runs. A probe that fails proves nothing by itself, so:
  - a listener on the host, TCP and UDP, must first be reached with the filter off, then not with it on;
  - with it on, every probe must raise the filter's own counter: TCP, UDP, DNS, multicast and IPv6, to the host's address, another
    address of the host, the local network's router and a public address. No probe is sent to a public address with the filter off;
  - in the installation state the same holds for everything except its row in the table.
- No browser is started in the installation state.
- Files go in over SSH: a git bundle of the unpushed commits, and the Python packages with their hashes. Nothing is mounted.
- A host firewall that refuses forwarded traffic by default can also refuse the NAT network. That is checked first, and
  changing the host's firewall needs its operator.

## 4. Provisioning, in order
Each step ends with a record. A failed check stops the plan.

1. Host limits of section 2; libvirt's state recorded.
2. Installation image: Debian's network installer for amd64, its `SHA512SUMS` and the signature. The signing key's fingerprint
   is compared with the one Debian publishes, over a separate path. Alternative: Debian's cloud image, if its checksums
   are signed the same way. No image is used on the strength of HTTPS alone.
3. The two networks and filters are defined; then the machine, in the installation state.
4. Unattended minimal installation: root by SSH key only, one ordinary account, no recommended packages. Archives as in
   `SYSTEM-BROWSER.md` section 7.
5. Snapshot **base**: Debian without Splitweb and without a browser.
6. Packages of `SYSTEM-BROWSER.md` section 7, shell and headed. Versions, origins and hashes recorded; `chromium-sandbox` and
   Widevine absent. If Debian has moved to another major version by then, the version floors are reviewed first.
7. Root-owned checkout and virtual environment; packages by hash; Playwright's own browsers are not installed.
8. A service account without login, home directory or write access to any of it.
9. Snapshot **ready**, then the closed state. The checks of section 3 are repeated.

## 5. Validation
| Step | Check | Passes when |
|---|---|---|
| V1 | System: kernel, user-namespace and AppArmor settings, clock, package state | recorded; no setuid helper |
| V2 | `check_browser.py` on both backends, as the service account | all boundary and function checks pass |
| V3 | Negative checks: file writable by the account, changed file, version below the floor, foreign package revision, lists older than 7 days, clock behind and ahead | each refused with a message that names the cause |
| V4 | Server suites with `SPLITWEB_TEST_SOURCE=system`, shell and then headed; the end line names Debian's executable and the count of launches | all pass, or each difference is explained; no test falls back |
| V5 | Differences to the pinned builds on local pages: text positions, pixels, codecs, third-party cookies | listed and explained one by one |
| V6 | Browser's own traffic, section 6 | complete list for each backend |
| V7 | Memory of a session and of the suites | below the limits; compared with the recorded figures |
| V8 | Package lists: how often the archive signs new ones, against the 7-day limit (D-237); a missed refresh | warning at 3 days, refusal at 7 |
| V9 | After a stop: processes, X servers, directories | nothing left |

A major version is added to the qualified list only after V2 and V4 pass on both backends. An installation of
a real update is tested once, from the browser of `trixie` to the one of `trixie-security`; with open sessions it belongs to phase 5.

## 6. What the browser asks for on its own
The question is what leaves the machine without a page or a user asking for it. Nothing is blocked by name; the
result is evidence for later decisions (D-239).

**Three observers, compared with each other**
1. The network guard's log: host, port, method, time.
2. Packet counters and a capture inside the guest for the server's account, **loopback included**. The guard runs under the
   same account, but in stages A and B it resolves no name and connects only to the test pages and the recorder. So
   everything except connections to the guard, the test pages and the recorder must be zero: DNS, UDP and direct TCP, to
   local services too. Anything else goes around the guard. No local DNS stub is used: it would hide queries behind another account.
3. The packet filter's counter outside the guest, which the guest cannot change.

**Runs.** Each backend with a new profile, three times: 30 minutes with an empty page, 30 minutes with a local page that
is used, and once 8 hours with an empty page. The pinned builds, on the development host, are the comparison.

| Stage | Network answers | Shows |
|---|---|---|
| A | the guard refuses every destination that is not a local page | who is asked first, and how often it is repeated |
| B | a test policy of the guard connects every destination to a recording server inside the guest, whatever its name; the server has no trusted certificate | names asked after the first answer; no content of HTTPS |
| C | the real services | **not planned; needs separate approval** |

Each destination is listed with its purpose where Chromium's source or documentation shows it, and with the setting or policy
that ends it, if there is one. A setting is preferred to a filter. What stays unexplained is listed as such.

## 7. End of the phase
A report with every table above, an independent review, and a stop before phase 4. Before that: the machine is shut down,
the image compacted, and the snapshots listed. Removing the machine, its networks and filters is one documented command each,
and touches nothing else on the host.
