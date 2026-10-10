#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Rate-controlled TCP message sender for load testing.

Connects to a TCP port and sends newline-delimited JSON payloads at a precise rate.
Each message: {"ts": <epoch_ms>, "seq": <N>, "value": <random_0_100>}\n
"""

import argparse
import json
import random
import socket
import sys
import time


def parse_args():
    p = argparse.ArgumentParser(description="Load test TCP sender")
    p.add_argument("--host", required=True, help="TCP target host")
    p.add_argument("--port", type=int, required=True, help="TCP target port")
    p.add_argument("--rate", type=float, required=True, help="Messages per second")
    p.add_argument("--duration", type=float, required=True, help="Duration in seconds")
    p.add_argument("--output", help="JSONL output file for sent records")
    p.add_argument("--label", default="tcp_load", help="Label for log messages")
    return p.parse_args()


def main():
    args = parse_args()

    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.settimeout(10)
    try:
        sock.connect((args.host, args.port))
    except (socket.error, socket.timeout) as e:
        print(f"[{args.label}] Connection failed: {e}", file=sys.stderr)
        sys.exit(1)

    print(f"[{args.label}] Connected to {args.host}:{args.port}", file=sys.stderr)
    print(f"[{args.label}] TCP send: {args.rate} msg/s for {args.duration}s", file=sys.stderr)

    interval = 1.0 / args.rate
    records = []
    seq = 0
    errors = 0
    deadline = time.perf_counter()
    end_time = time.perf_counter() + args.duration

    while time.perf_counter() < end_time:
        now_ms = time.time() * 1000
        payload = json.dumps({
            "ts": now_ms,
            "seq": seq,
            "value": round(random.uniform(0, 100), 3),
        }) + "\n"

        try:
            sock.sendall(payload.encode())
            records.append({"seq": seq, "ts_sent": now_ms})
        except socket.error:
            errors += 1

        seq += 1
        deadline += interval
        sleep_time = deadline - time.perf_counter()
        if sleep_time > 0:
            time.sleep(sleep_time)

    sock.close()
    print(f"[{args.label}] Sent {len(records)} messages ({errors} errors)", file=sys.stderr)

    if args.output:
        with open(args.output, "w") as f:
            for r in records:
                f.write(json.dumps(r) + "\n")


if __name__ == "__main__":
    main()
