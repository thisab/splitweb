"""Check that a ScanCode Toolkit run completed and its JSON report is complete.

Usage: python check_scancode_report.py REPORT.json SOURCE_DIR SCAN_LOG

Operational checks only; licence and copyright findings never fail this check.
Fails (exit status 1) when:
- the report is missing, is not valid JSON or lacks the expected structure;
- the report header or any file lists scan errors;
- the scanner's console output contains an error message or a traceback
  (some internal errors are printed but not counted in the report);
- the files in the report differ from the files expected in SOURCE_DIR.

The expected files are derived from SOURCE_DIR with ScanCode's own default
exclusions (commoncode.resource.skip_ignored: special files and version-control
metadata such as .gitignore), so the check follows the scanner, not a fixed
count. Run it with the Python environment where ScanCode is installed.
"""

import json
import os
import sys

from commoncode.resource import skip_ignored


def expected_files(root):
    found = set()
    for top, dirs, files in os.walk(root):
        dirs[:] = sorted(d for d in dirs if not skip_ignored(os.path.join(top, d)))
        for name in files:
            path = os.path.join(top, name)
            if not skip_ignored(path):
                found.add(os.path.relpath(path, root).replace(os.sep, "/"))
    return found


def excluded_files(root, expected):
    out = []
    for top, _dirs, files in os.walk(root):
        for name in files:
            rel = os.path.relpath(os.path.join(top, name), root).replace(os.sep, "/")
            if rel not in expected:
                out.append(rel)
    return sorted(out)


def main(argv):
    if len(argv) != 4:
        print(__doc__.strip().splitlines()[2])
        return 2
    report_path, root, log_path = argv[1:]
    problems = []

    try:
        with open(report_path, encoding="utf-8") as f:
            report = json.load(f)
        header = report["headers"][0]
        entries = report["files"]
        reported = {
            e["path"].split("/", 1)[1] if "/" in e["path"] else e["path"]
            for e in entries if e["type"] == "file"
        }
        scan_errors = list(header.get("errors", []))
        for e in entries:
            scan_errors += [e["path"] + ": " + m for m in e.get("scan_errors", [])]
    except (OSError, ValueError, KeyError, IndexError, TypeError, AttributeError) as exc:
        print("invalid or missing report:", exc)
        return 1

    with open(log_path, encoding="utf-8", errors="replace") as f:
        log_errors = [
            line.rstrip() for line in f
            if line.startswith(("ERROR", "Traceback (most recent call last)"))
        ]

    expected = expected_files(root)
    missing = sorted(expected - reported)
    extra = sorted(reported - expected)

    print("tool:", header.get("tool_name"), header.get("tool_version"))
    print("files expected:", len(expected), "reported:", len(reported))
    print("excluded by the scanner's defaults:", excluded_files(root, expected))
    if scan_errors:
        problems.append("%d scan errors, first: %s" % (len(scan_errors), scan_errors[0][:300]))
    if log_errors:
        problems.append("%d error lines in the scanner output, first: %s"
                        % (len(log_errors), log_errors[0][:300]))
    if missing:
        problems.append("%d expected files missing from the report, first: %s"
                        % (len(missing), missing[:5]))
    if extra:
        problems.append("%d unexpected files in the report, first: %s" % (len(extra), extra[:5]))
    if not expected:
        problems.append("no files to scan")

    for p in problems:
        print("FAIL:", p)
    print("RESULT:", "fail" if problems else "ok")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
