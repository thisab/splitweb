"""Memory regression check for the test describer (tests/describe.c, checker decoding).

Usage: python3 libsplitweb/tests/describe_memory.py SW_DESCRIBE

Each input in tests/regress/ declares an image whose decoded_size is far larger than its
encoded data can produce. The checker must use memory only for the bytes it decodes, as the
Python reference does: each run must exit 0 with a peak resident set below RSS_MAX. A
checker that makes the declared size resident fails here with at most that size touched
(about 300 MiB for huge_decoded_size.in), under an address-space cap that keeps a defect
from reaching the rest of the host. Linux and other hosts with getrusage only.
"""
import os
import resource
import subprocess
import sys
from pathlib import Path

REGRESS = Path(__file__).resolve().parent / "regress"
RSS_MAX = 64 << 10          # KiB (ru_maxrss), including the forked interpreter
AS_CAP = 1 << 30            # bytes of address space for each run
CPU_CAP = 60                # seconds


def limits():
    resource.setrlimit(resource.RLIMIT_AS, (AS_CAP, AS_CAP))
    resource.setrlimit(resource.RLIMIT_CPU, (CPU_CAP, CPU_CAP))


def main():
    exe = sys.argv[1]
    bad = 0
    files = sorted(REGRESS.glob("*.in"))
    for path in files:
        for mode in (["--session"], []):
            p = subprocess.Popen([exe] + mode + [str(path)], stdout=subprocess.DEVNULL,
                                 stderr=subprocess.DEVNULL, preexec_fn=limits)
            _, status, ru = os.wait4(p.pid, 0)
            code = os.waitstatus_to_exitcode(status)
            ok = code == 0 and ru.ru_maxrss < RSS_MAX
            bad += not ok
            print(f"{'ok ' if ok else 'BAD'} {path.name} {' '.join(mode) or '--decoder'}: "
                  f"exit {code}, peak RSS {ru.ru_maxrss} KiB (limit {RSS_MAX})")
    print(f"describe memory: {len(files) * 2 - bad} ok, {bad} failed")
    return 1 if bad or not files else 0


if __name__ == "__main__":
    sys.exit(main())
