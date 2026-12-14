"""Test-only containment check (D8.5): every process descended from a root process must stay
in one cgroup subtree (the bounded scope the test runs in).

Identity: a process is (pid, start time in clock ticks since boot, /proc/PID/stat field 22),
so a reused pid is never mistaken for a process this test started. A process is owned when
its parent is an owned process that is alive in the same scan and started no later than it;
once owned it stays tracked by identity, also after it is reparented or moves to another
cgroup.

This is detection by sampling, not prevention: a process that lives shorter than the scan
interval, or that leaves the subtree and comes back between two scans, is not seen; the
kernel does not stop a process from being moved. Only the cgroup limit itself is enforced by
the kernel, and only for the processes that stay inside it.

terminate() signals only owned processes whose identity is re-checked just before each signal.
"""
import os
import signal
import time


class ProcReader:
    """Reads /proc. Replaced by a fake in the tests."""

    def snapshot(self):
        """{pid: (ppid, start_ticks, comm)} of every process visible now."""
        out = {}
        for d in os.listdir("/proc"):
            if d.isdigit():
                st = self.stat(int(d))
                if st:
                    out[int(d)] = st
        return out

    def stat(self, pid):
        try:
            with open(f"/proc/{pid}/stat") as f:
                s = f.read()
        except OSError:
            return None
        try:
            comm = s[s.index("(") + 1:s.rindex(")")]
            rest = s[s.rindex(")") + 2:].split()
            return int(rest[1]), int(rest[19]), comm
        except (ValueError, IndexError):
            return None

    def cgroup(self, pid):
        try:
            with open(f"/proc/{pid}/cgroup") as f:
                for line in f:
                    if line.startswith("0::"):
                        return line[3:].strip()
        except OSError:
            return None
        return None

    def kill(self, pid, sig):
        os.kill(pid, sig)


def own_cgroup():
    return ProcReader().cgroup(os.getpid())


class Checker:
    def __init__(self, root_pid, intended, reader=None):
        self.reader = reader or ProcReader()
        self.intended = intended.rstrip("/")
        st = self.reader.stat(root_pid)
        if st is None:
            raise ValueError(f"root process {root_pid} not found")
        self.root = (root_pid, st[1])
        self.owned = {self.root: {"comm": st[2], "ppid": st[0], "first_seen": 0.0}}
        self.violations = []
        self.scans = 0
        self.last_t = None
        self.max_gap = 0.0

    def inside(self, cg):
        return cg == self.intended or cg.startswith(self.intended + "/")

    def scan(self, t):
        """One observation at time t (seconds). Returns the violations first seen now."""
        snap = self.reader.snapshot()
        self.scans += 1
        if self.last_t is not None:
            self.max_gap = max(self.max_gap, t - self.last_t)
        self.last_t = t
        alive = {pid: start for (pid, start) in self.owned if snap.get(pid, (None, None))[1] == start}
        grew = True
        while grew:                                   # children of processes found in this scan too
            grew = False
            for pid, (ppid, start, comm) in snap.items():
                if pid in alive or (pid, start) in self.owned:
                    continue
                if ppid in alive and start >= alive[ppid]:
                    self.owned[(pid, start)] = {"comm": comm, "ppid": ppid, "first_seen": t}
                    alive[pid] = start
                    grew = True
        new = []
        for ident, rec in self.owned.items():
            pid, start = ident
            if alive.get(pid) != start:
                rec.setdefault("gone", t)
                continue
            cg = self.reader.cgroup(pid)
            if cg is None:
                continue
            rec.setdefault("first_cgroup", cg)
            rec["last_cgroup"] = cg
            rec["last_seen"] = t
            if not self.inside(cg) and "violation" not in rec:
                rec["violation"] = {"t": t, "cgroup": cg}
                v = {"pid": pid, "start": start, "comm": rec["comm"], "t": t, "cgroup": cg}
                self.violations.append(v)
                new.append(v)
        return new

    def alive(self):
        """Owned identities alive now (the root included)."""
        out = []
        for pid, start in self.owned:
            st = self.reader.stat(pid)
            if st and st[1] == start:
                out.append((pid, start))
        return out

    def terminate(self, idents, grace=5.0):
        """SIGTERM, then SIGKILL after `grace`, to owned processes only, each identity
        re-checked just before it is signalled. Returns {pid: outcome}."""
        res = {}
        idents = [i for i in idents if i in self.owned and i != self.root]

        def same(i):
            st = self.reader.stat(i[0])
            return bool(st) and st[1] == i[1]
        for sig in (signal.SIGTERM, signal.SIGKILL):
            left = [i for i in idents if same(i)]
            for i in left:
                try:
                    self.reader.kill(i[0], sig)
                    res[i[0]] = sig.name
                except OSError as e:
                    res[i[0]] = f"{sig.name} failed: {e}"
            end = time.monotonic() + (grace if sig == signal.SIGTERM else 2.0)
            while any(same(i) for i in idents) and time.monotonic() < end:
                time.sleep(0.05)
        for i in idents:
            if same(i):
                res[i[0]] = res.get(i[0], "") + "; still alive"
        return res

    def summary(self):
        recs = list(self.owned.values())
        return {"intended": self.intended, "scans": self.scans, "max_scan_gap_s": round(self.max_gap, 3),
                "owned_seen": len(recs),
                "owned_by_comm": _count(r["comm"] for r in recs),
                "violations": self.violations,
                "first_observed_outside": sum(1 for r in recs if "first_cgroup" in r
                                              and not self.inside(r["first_cgroup"])),
                "never_observed_cgroup": sum(1 for r in recs if "first_cgroup" not in r)}


def _count(items):
    out = {}
    for x in items:
        out[x] = out.get(x, 0) + 1
    return dict(sorted(out.items()))
