#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Serial log metrics collector for load testing.

Tails a serial.log file and parses firmware diagnostic sentinels into JSONL.

Parsed patterns:
  [SYSTEST] dlq:<n>               — DLQ count (every ~2s in flash mode)
  I (xxx) diag: heap=.../...      — Full diagnostics (every 30s from diag_reporter.c)
  [N] 'pipeline_id': ...msgs=N   — Pipeline stats from pipeline_router_dump_status()
"""

import argparse
import json
import os
import re
import signal
import sys
import time

# Match: I (12345) diag: heap=187432/152000 pool_avail=28 pool_hwm=12 drops_q0=45 drops_q1=2 dlq=3 dlq_total=3 rssi=-62
DIAG_RE = re.compile(
    r"diag:\s+heap=(\d+)/(\d+)\s+pool_avail=(\d+)\s+pool_hwm=(\d+)\s+"
    r"drops_q0=(\d+)\s+drops_q1=(\d+)\s+dlq=(-?\d+)\s+dlq_total=(\d+)\s+rssi=(-?\d+)"
)

# Match: [SYSTEST] dlq:3
DLQ_RE = re.compile(r"\[SYSTEST\]\s+dlq:(\d+)")

# Match: [0] 'lt001': ...msgs=612
PIPELINE_RE = re.compile(r"\[(\d+)\]\s+'([^']+)':\s+.*?msgs=(\d+)")


def parse_args():
    p = argparse.ArgumentParser(description="Serial log metrics collector")
    p.add_argument("--serial-log", required=True, help="Path to serial.log file")
    p.add_argument("--output", required=True, help="JSONL output file")
    p.add_argument("--interval", type=float, default=0.5,
                   help="Polling interval in seconds (default: 0.5)")
    return p.parse_args()


def tail_and_parse(log_path, out_path, interval):
    """Tail serial log, parse sentinels, write JSONL."""
    running = True

    def handle_signal(signum, frame):
        nonlocal running
        running = False

    signal.signal(signal.SIGTERM, handle_signal)
    signal.signal(signal.SIGINT, handle_signal)

    # Wait for the file to exist
    while not os.path.exists(log_path) and running:
        time.sleep(interval)

    with open(log_path, "r", errors="replace") as fin, \
         open(out_path, "w") as fout:

        # Seek to end — only collect metrics from now
        fin.seek(0, 2)

        while running:
            line = fin.readline()
            if not line:
                time.sleep(interval)
                continue

            ts = time.time()

            m = DLQ_RE.search(line)
            if m:
                record = {
                    "wall_ts": ts,
                    "type": "dlq_sentinel",
                    "dlq_count": int(m.group(1)),
                }
                fout.write(json.dumps(record) + "\n")
                fout.flush()
                continue

            m = DIAG_RE.search(line)
            if m:
                record = {
                    "wall_ts": ts,
                    "type": "diag",
                    "heap_free": int(m.group(1)),
                    "heap_min": int(m.group(2)),
                    "pool_avail": int(m.group(3)),
                    "pool_hwm": int(m.group(4)),
                    "drops_q0": int(m.group(5)),
                    "drops_q1": int(m.group(6)),
                    "dlq_count": int(m.group(7)),
                    "dlq_total": int(m.group(8)),
                    "rssi": int(m.group(9)),
                }
                fout.write(json.dumps(record) + "\n")
                fout.flush()
                continue

            m = PIPELINE_RE.search(line)
            if m:
                record = {
                    "wall_ts": ts,
                    "type": "pipeline_stats",
                    "pipeline_idx": int(m.group(1)),
                    "id": m.group(2),
                    "msgs_processed": int(m.group(3)),
                }
                fout.write(json.dumps(record) + "\n")
                fout.flush()

    print("[metrics_collector] Stopped", file=sys.stderr)


def main():
    args = parse_args()
    print(f"[metrics_collector] Tailing {args.serial_log} → {args.output}", file=sys.stderr)
    tail_and_parse(args.serial_log, args.output, args.interval)


if __name__ == "__main__":
    main()
