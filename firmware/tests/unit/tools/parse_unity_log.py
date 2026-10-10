#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Parse Unity test output from ESP-IDF serial log and write results.json.

Extracts per-test PASS/FAIL/IGNORE results from Unity output format:
    /path/to/test.c:LINE:test name:PASS
    /path/to/test.c:LINE:test name:FAIL: Expected X Was Y
    /path/to/test.c:LINE:test name:IGNORE: reason

Usage:
    python3 parse_unity_log.py --log .unittest_tmp/run_*.log --output results.json
    python3 parse_unity_log.py --log .unittest_tmp/run_*.log --mode flash -o results.json
"""

import argparse
import json
import os
import re
import sys
from datetime import datetime

# Strip ANSI escape codes
ANSI_RE = re.compile(r"\x1b\[[0-9;]*m")

# Unity result line: /path/test.c:LINE:test name:STATUS[:message]
# The test name can contain colons, so we match from the right side
RESULT_RE = re.compile(
    r"^(.+\.c):(\d+):(.+?):(PASS|FAIL|IGNORE)(.*)$"
)

# Unity summary line: "254 Tests 0 Failures 1 Ignored"
SUMMARY_RE = re.compile(
    r"(\d+)\s+Tests\s+(\d+)\s+Failures?\s+(\d+)\s+Ignored"
)


def extract_component(filepath):
    """Extract component name from file path.

    components/gateway_core/test/test_dead_letter.c -> gateway_core
    """
    m = re.search(r"components/([^/]+)/test/", filepath)
    return m.group(1) if m else "unknown"


def extract_module(filepath):
    """Extract module name from test filename.

    test_mqtt_listen.c -> mqtt_listen
    """
    basename = os.path.basename(filepath)
    m = re.match(r"test_(.+)\.c$", basename)
    return m.group(1) if m else basename


def make_relative(filepath):
    """Make path relative by stripping everything before components/."""
    idx = filepath.find("components/")
    if idx >= 0:
        return filepath[idx:]
    return filepath


def parse_log(log_path):
    """Parse Unity log file and return list of test results + summary."""
    tests = []
    summary = None

    with open(log_path, errors="replace") as f:
        for line in f:
            clean = ANSI_RE.sub("", line).strip()
            if not clean:
                continue

            # Check for result line
            m = RESULT_RE.match(clean)
            if m:
                filepath = m.group(1)
                lineno = int(m.group(2))
                test_name = m.group(3)
                status = m.group(4)
                extra = m.group(5).strip()

                # Strip leading ": " from message
                message = None
                if extra.startswith(":"):
                    message = extra[1:].strip()

                tests.append({
                    "name": test_name,
                    "status": status,
                    "file": make_relative(filepath),
                    "line": lineno,
                    "component": extract_component(filepath),
                    "module": extract_module(filepath),
                    "message": message,
                })
                continue

            # Check for summary line
            m = SUMMARY_RE.search(clean)
            if m:
                summary = {
                    "total": int(m.group(1)),
                    "fail": int(m.group(2)),
                    "ignored": int(m.group(3)),
                }
                summary["pass"] = (
                    summary["total"] - summary["fail"] - summary["ignored"]
                )

    # Compute summary from parsed tests if not found in log
    if summary is None:
        summary = {
            "total": len(tests),
            "pass": sum(1 for t in tests if t["status"] == "PASS"),
            "fail": sum(1 for t in tests if t["status"] == "FAIL"),
            "ignored": sum(1 for t in tests if t["status"] == "IGNORE"),
        }

    return tests, summary


def extract_timestamp(log_path):
    """Extract timestamp from log filename: run_YYYYMMDD_HHMMSS.log."""
    basename = os.path.basename(log_path)
    m = re.search(r"run_(\d{8})_(\d{6})", basename)
    if m:
        d, t = m.group(1), m.group(2)
        return f"{d[:4]}-{d[4:6]}-{d[6:8]}T{t[:2]}:{t[2:4]}:{t[4:6]}"
    return datetime.now().strftime("%Y-%m-%dT%H:%M:%S")


def main():
    p = argparse.ArgumentParser(description="Parse Unity test log")
    p.add_argument("--log", required=True, help="Path to Unity log file")
    p.add_argument("--mode", default="unknown",
                   help="Run mode (flash)")
    p.add_argument("--output", "-o", default=None,
                   help="Output results.json path")
    args = p.parse_args()

    tests, summary = parse_log(args.log)

    if not tests:
        print("No Unity test results found in log", file=sys.stderr)
        sys.exit(1)

    results = {
        "run_mode": args.mode,
        "timestamp": extract_timestamp(args.log),
        "log_file": os.path.basename(args.log),
        "tests": tests,
        "summary": summary,
    }

    output_path = args.output
    if output_path is None:
        output_path = os.path.join(os.path.dirname(args.log), "results.json")

    with open(output_path, "w") as f:
        json.dump(results, f, indent=2)

    print(f"Parsed {len(tests)} tests: "
          f"{summary['pass']} pass, {summary['fail']} fail, "
          f"{summary['ignored']} ignored",
          file=sys.stderr)
    print(f"Results: {output_path}", file=sys.stderr)


if __name__ == "__main__":
    main()
