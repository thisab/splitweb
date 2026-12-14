"""D8.7 stage C, the server soak (D8-VALIDATION §11.2, §11.7, D-185): its fixed configuration
and the decisions that do not depend on processes, so that they can be tested without
Chromium. Test code only; d85run.py uses it for --soak c1 and --soak c2.

Safeguards, two mechanisms that stay distinct:
- preventive stop (1600 MiB in the scope): it latches the first time a sample or a burst's
  own peak reaches it. The burst in progress may finish while every emergency condition stays
  satisfied; no further burst starts. The final idle readings are still taken.
- emergency abort (above 1792 MiB = 1.75 GiB in the scope, host available memory below 4 GiB,
  memory pressure, too many processes, containment, the overall deadline): checked on every
  sample, during a burst too; the clients are ended at once and nothing else starts.
A campaign cut short by either is incomplete: a finding, never an acceptance pass.
"""

MIB = 1 << 20

SCOPE_LIMIT_MIB = 2048
PREVENTIVE_STOP_MIB = 1600
EMERGENCY_ABORT_MIB = 1792              # 1.75 GiB, the D8.5 abort (d85run.ABORT_CGROUP)
HOST_AVAIL_START_KIB = 8 << 20          # before the start
HOST_AVAIL_RUN_KIB = 4 << 20            # during the run (d85run.ABORT_AVAIL_KIB)
PSI_START_MAX = 5.0
PSI_RUN_MAX = 20.0                      # d85run.ABORT_PSI_SOME10
PROCS_PER_SESSION = 40                  # d85run.ABORT_PROCS_PER_SESSION

MAX_BURSTS = 30                         # the planned maximum; C2 runs fewer (SOAKS, D-187)
CONFIGS = "A,B,C,D"
BURST_IDLE_S = 15
FINAL_IDLE_S = (15, 60, 300)            # after the last burst's release; 15 s is its own idle point
FIRST_WINDOW, SECOND_WINDOW = (11, 20), (21, 30)

# The overall deadline. A burst took 33 to 37 s and a burst cycle, with its 15 s idle and its
# readings, 48 to 52 s in D8.5 (§9.10, §9.11). The budget per cycle is twice that, for slowing
# under growth. A burst starts only if its budget and the final phase still fit before the
# deadline; the deadline itself is an emergency abort.
STARTUP_BUDGET_S = 120                  # gallery files, server preflight, baseline
CYCLE_BUDGET_S = 100
FINAL_IDLE_BUDGET_S = 300 + 60          # the final idle readings and their margin
FINAL_DIAG_BUDGET_S = 600               # C2 only: pre-diagnostic reading, walk, collection, readings
SHUTDOWN_MARGIN_S = 300                 # for the outer `timeout`: stopping and cleanup checks

SOAKS = {
    # C1: authoritative. No diagnostic instrumentation in the server.
    "c1": {"bursts": 30, "diag": None, "final_walk": False, "final_gc": False},
    # C2: diagnostic. The light observer, then once after the 300 s reading: the cycle walk and
    # one full collection. At most 8 bursts (D-187): C1 reached the preventive stop in burst 8,
    # and C2 is attribution, not an acceptance verdict.
    "c2": {"bursts": 8, "diag": "light", "final_walk": True, "final_gc": True},
}


def final_budget_s(soak):
    return FINAL_IDLE_BUDGET_S + (FINAL_DIAG_BUDGET_S if SOAKS[soak]["final_gc"] else 0)


def bursts_of(soak):
    return SOAKS[soak]["bursts"]


def deadline_s(soak):
    """The approved fixed deadline, computed for MAX_BURSTS whatever the soak's burst count:
    C2's cap at 8 bursts (D-187) leaves its 4080 s deadline unchanged."""
    return STARTUP_BUDGET_S + MAX_BURSTS * CYCLE_BUDGET_S + final_budget_s(soak)


def outer_timeout_s(soak):
    return deadline_s(soak) + SHUTDOWN_MARGIN_S


def plan(soak, bursts=None):
    """The fixed configuration of a soak run, as recorded in its summary."""
    s = SOAKS[soak]
    bursts = bursts_of(soak) if bursts is None else bursts
    return {"soak": soak, "authoritative": soak == "c1", "configs": CONFIGS, "bursts": bursts,
            "sessions": 4 * bursts, "burst_idle_s": BURST_IDLE_S, "final_idle_s": list(FINAL_IDLE_S),
            "preventive_stop_mib": PREVENTIVE_STOP_MIB, "emergency_abort_mib": EMERGENCY_ABORT_MIB,
            "scope_limit_mib": SCOPE_LIMIT_MIB, "host_avail_start_mib": HOST_AVAIL_START_KIB >> 10,
            "host_avail_run_mib": HOST_AVAIL_RUN_KIB >> 10, "deadline_s": deadline_s(soak),
            "cycle_budget_s": CYCLE_BUDGET_S, "final_budget_s": final_budget_s(soak),
            "diag": s["diag"], "final_walk": s["final_walk"], "final_gc": s["final_gc"]}


class Safeguards:
    """The run's stop and abort state. check() is called with every resource sample (the
    sampler thread), burst_peak() with each burst's own cgroup peak, may_start() before each
    burst. Both states latch: nothing clears them."""

    def __init__(self, abort_bytes, preventive_bytes=None, deadline=None, n_sessions=1,
                 avail_min_kib=HOST_AVAIL_RUN_KIB, psi_max=PSI_RUN_MAX, procs_per_session=PROCS_PER_SESSION):
        if preventive_bytes is not None and preventive_bytes >= abort_bytes:
            raise ValueError("the preventive stop must lie below the emergency abort")
        self.abort_bytes, self.preventive_bytes, self.deadline = abort_bytes, preventive_bytes, deadline
        self.n_sessions, self.avail_min_kib, self.psi_max = n_sessions, avail_min_kib, psi_max
        self.procs_per_session = procs_per_session
        self.abort = None       # (t, reason): emergency
        self.stop = None        # (t, reason): preventive

    def emergency(self, s, now):
        """The emergency reason a sample gives, or None."""
        if s.get("cg_current") and s["cg_current"] > self.abort_bytes:
            return f"cgroup memory {s['cg_current'] >> 20} MiB above {self.abort_bytes >> 20} MiB"
        if s.get("avail_kib") is not None and s["avail_kib"] < self.avail_min_kib:
            return f"host available memory {s['avail_kib'] >> 10} MiB"
        if s.get("psi_some10") is not None and s["psi_some10"] > self.psi_max:
            return f"memory pressure some avg10={s['psi_some10']}"
        if s.get("server_tree_procs", 0) > self.procs_per_session * max(1, self.n_sessions) + 1:
            return f"{s['server_tree_procs']} processes in the server tree"
        if self.deadline is not None and now > self.deadline:
            return f"run longer than its {self.deadline} s deadline"
        return None

    def check(self, s, now):
        """Returns "abort" when this sample newly sets the emergency abort, "stop" when it newly
        latches the preventive stop, else None."""
        if self.abort:
            return None
        why = self.emergency(s, now)
        if why:
            self.abort = (now, why)
            return "abort"
        if self.preventive_bytes is not None and not self.stop and s.get("cg_current") \
                and s["cg_current"] >= self.preventive_bytes:
            self.stop = (now, f"cgroup memory {s['cg_current'] >> 20} MiB reached the "
                              f"{self.preventive_bytes >> 20} MiB preventive stop")
            return "stop"
        return None

    def set_abort(self, now, why):
        if not self.abort:
            self.abort = (now, why)

    def burst_peak(self, k, peak, now):
        """A burst's own cgroup peak (memory.peak) catches what sampling may miss."""
        if self.preventive_bytes is not None and not self.stop and peak and peak >= self.preventive_bytes:
            self.stop = (now, f"burst {k} cgroup peak {peak >> 20} MiB reached the "
                              f"{self.preventive_bytes >> 20} MiB preventive stop")
            return True
        return False

    def may_start(self, k, now, cycle_budget=0, final_budget=0):
        """None if burst k may start, else why not."""
        if self.abort:
            return f"emergency abort: {self.abort[1]}"
        if self.stop:
            return f"preventive stop: {self.stop[1]}"
        if self.deadline is not None and now + cycle_budget + final_budget > self.deadline:
            return (f"deadline: burst {k} and the final phase ({cycle_budget} + {final_budget} s) would not "
                    f"fit before {self.deadline} s (now {now:.0f} s)")
        return None


def plateau(values, margin, first=FIRST_WINDOW, second=SECOND_WINDOW):
    """The plateau test of criterion 4: the maximum over bursts first[0]..first[1] against the
    maximum over second[0]..second[1]. values: {burst: value or None} at an equivalent point.
    Not evaluable (never a pass) when any burst of either window has no value."""
    w1 = range(first[0], first[1] + 1)
    w2 = range(second[0], second[1] + 1)
    missing = [k for k in list(w1) + list(w2) if values.get(k) is None]
    if missing:
        return {"evaluable": False, "pass": None, "missing": missing, "margin": margin,
                "why": "incomplete campaign: not every burst of both windows has a reading"}
    m1, m2 = max(values[k] for k in w1), max(values[k] for k in w2)
    return {"evaluable": True, "pass": m2 - m1 <= margin, "max_first": m1, "max_second": m2,
            "growth": m2 - m1, "margin": margin, "missing": []}


# The final C2 steps: each waits at most this long for the server's observer.
FINAL_STEP_TIMEOUT_S = 600
# The cycle walk gets a memory budget: what remains below the preventive stop, less this margin,
# at the moment it is requested; when its estimate exceeds the budget it is skipped and recorded.
WALK_MARGIN_MIB = 100
