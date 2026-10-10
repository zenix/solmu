#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Rate-controlled HTTP POST sender for load testing.

Sends JSON payloads at a precise rate using requests.
Each message: {"ts": <epoch_ms>, "seq": <N>, "value": <random_0_100>}
"""

import argparse
import base64
import json
import random
import sys
import time

import requests


def parse_args():
    p = argparse.ArgumentParser(description="Load test HTTP POST sender")
    p.add_argument("--url", required=True, help="HTTP POST target URL")
    p.add_argument("--rate", type=float, required=True, help="Requests per second")
    p.add_argument("--duration", type=float, required=True, help="Duration in seconds")
    p.add_argument("--output", help="JSONL output file for sent records")
    p.add_argument("--label", default="http_load", help="Label for log messages")
    p.add_argument("--device-id", default="loadtest", help="Device ID header value")
    p.add_argument("--auth-basic", metavar="USER:PASS",
                   help="HTTP Basic auth credentials (e.g. 'device1:secret')")
    return p.parse_args()


def main():
    args = parse_args()

    interval = 1.0 / args.rate
    records = []
    seq = 0
    errors = 0
    deadline = time.perf_counter()
    end_time = time.perf_counter() + args.duration

    session = requests.Session()
    headers = {
        "Content-Type": "application/json",
        "X-Device-Id": args.device_id,
    }
    if args.auth_basic:
        b64 = base64.b64encode(args.auth_basic.encode()).decode()
        headers["Authorization"] = f"Basic {b64}"
    session.headers.update(headers)

    print(f"[{args.label}] HTTP POST: {args.rate} req/s for {args.duration}s → {args.url}",
          file=sys.stderr)

    while time.perf_counter() < end_time:
        now_ms = time.time() * 1000
        payload = json.dumps({
            "ts": now_ms,
            "seq": seq,
            "value": round(random.uniform(0, 100), 3),
        })

        try:
            resp = session.post(args.url, data=payload, timeout=5)
            status = resp.status_code
        except requests.RequestException as e:
            status = 0
            errors += 1

        records.append({"seq": seq, "ts_sent": now_ms, "http_status": status})
        seq += 1
        deadline += interval
        sleep_time = deadline - time.perf_counter()
        if sleep_time > 0:
            time.sleep(sleep_time)

    session.close()

    print(f"[{args.label}] Sent {len(records)} requests ({errors} errors)", file=sys.stderr)

    if args.output:
        with open(args.output, "w") as f:
            for r in records:
                f.write(json.dumps(r) + "\n")


if __name__ == "__main__":
    main()
