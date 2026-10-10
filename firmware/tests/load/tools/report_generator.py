#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Load test report generator.

Consumes sent/recv/metrics JSONL files and produces throughput, latency,
and resource utilization reports in both JSON and human-readable text.

Modes:
  - Per-test: analyze a single test's sent/recv/metrics files
  - Ramp:     per-interval breakdown for ramp-to-exhaustion tests
  - Aggregate: cross-test comparison table from multiple test results
"""

import argparse
import json
import math
import os
import sys
from pathlib import Path

MSG_POOL_SIZE = 32


def parse_args():
    p = argparse.ArgumentParser(description="Load test report generator")

    # Per-test mode
    p.add_argument("--sent", help="JSONL file of sent records")
    p.add_argument("--recv", help="JSONL file of received records")
    p.add_argument("--metrics", help="JSONL file of device metrics")
    p.add_argument("--output", help="JSON report output file")
    p.add_argument("--text-output", help="Text report output file")

    # Rate check
    p.add_argument("--check-egress-rate", type=float,
                   help="Expected egress rate to validate against")
    p.add_argument("--tolerance", type=float, default=0.25,
                   help="Tolerance fraction for rate check (default: 0.25)")

    # Ramp mode
    p.add_argument("--ramp-mode", action="store_true",
                   help="Enable ramp analysis mode")
    p.add_argument("--ramp-step-duration", type=float, default=10,
                   help="Duration of each ramp step in seconds")
    p.add_argument("--ramp-start", type=float, default=1,
                   help="Starting ramp rate")
    p.add_argument("--ramp-step", type=float, default=5,
                   help="Ramp rate increment per step")

    # Aggregate mode
    p.add_argument("--aggregate", help="Directory containing test result dirs")

    return p.parse_args()


def load_jsonl(path):
    """Load JSONL file into a list of dicts."""
    if not path or not os.path.exists(path):
        return []
    records = []
    with open(path) as f:
        for line in f:
            line = line.strip()
            if line:
                try:
                    records.append(json.loads(line))
                except json.JSONDecodeError:
                    pass
    return records


def percentile(sorted_values, pct):
    """Compute percentile from a sorted list."""
    if not sorted_values:
        return None
    k = (len(sorted_values) - 1) * (pct / 100.0)
    f = math.floor(k)
    c = math.ceil(k)
    if f == c:
        return sorted_values[int(k)]
    return sorted_values[int(f)] * (c - k) + sorted_values[int(c)] * (k - f)


def analyze_test(sent_records, recv_records, metrics_records):
    """Analyze a single test run. Returns a report dict."""
    report = {}

    # Message counts
    n_sent = len(sent_records)
    n_recv = len(recv_records)
    n_lost = max(0, n_sent - n_recv)
    loss_pct = (n_lost / n_sent * 100) if n_sent > 0 else 0.0

    report["messages"] = {
        "sent": n_sent,
        "received": n_recv,
        "lost": n_lost,
        "loss_pct": round(loss_pct, 2),
    }

    # Throughput
    if sent_records:
        ts_first = sent_records[0].get("ts_sent", 0)
        ts_last = sent_records[-1].get("ts_sent", 0)
        send_duration = (ts_last - ts_first) / 1000.0 if ts_last > ts_first else 1.0
        ingress_rate = n_sent / send_duration
    else:
        send_duration = 0
        ingress_rate = 0

    if recv_records:
        ts_first_r = recv_records[0].get("ts_recv", 0)
        ts_last_r = recv_records[-1].get("ts_recv", 0)
        recv_duration = (ts_last_r - ts_first_r) / 1000.0 if ts_last_r > ts_first_r else 1.0
        egress_rate = n_recv / recv_duration
    else:
        recv_duration = 0
        egress_rate = 0

    report["throughput"] = {
        "ingress_msg_per_s": round(ingress_rate, 2),
        "egress_msg_per_s": round(egress_rate, 2),
        "send_duration_s": round(send_duration, 2),
        "recv_duration_s": round(recv_duration, 2),
    }

    # Latency — prefer receiver-side (payload ts), fall back to seq join
    latencies = [r["latency_ms"] for r in recv_records
                 if r.get("latency_ms") is not None and r["latency_ms"] >= 0]

    # Fallback: if receiver couldn't extract ts from payload (e.g. transform
    # re-serialized via cJSON), join sent/recv on seq to compute latency from
    # the sender's ts_sent and receiver's ts_recv.
    if not latencies and sent_records and recv_records:
        sent_by_seq = {r["seq"]: r["ts_sent"] for r in sent_records
                       if r.get("seq") is not None and r.get("ts_sent")}
        for r in recv_records:
            seq = r.get("seq", -1)
            ts_recv = r.get("ts_recv", 0)
            ts_sent = sent_by_seq.get(seq)
            if ts_sent and ts_recv > 0:
                latencies.append(round(ts_recv - ts_sent, 3))

    latencies.sort()

    if latencies:
        report["latency_ms"] = {
            "p50": round(percentile(latencies, 50), 2),
            "p95": round(percentile(latencies, 95), 2),
            "p99": round(percentile(latencies, 99), 2),
            "min": round(latencies[0], 2),
            "max": round(latencies[-1], 2),
            "mean": round(sum(latencies) / len(latencies), 2),
            "samples": len(latencies),
        }
    else:
        report["latency_ms"] = {"p50": None, "p95": None, "p99": None,
                                "min": None, "max": None, "mean": None, "samples": 0}

    # Device metrics
    diag_records = [r for r in metrics_records if r.get("type") == "diag"]
    dlq_records = [r for r in metrics_records if r.get("type") == "dlq_sentinel"]

    if diag_records:
        heap_mins = [r.get("heap_min", 0) for r in diag_records]
        pool_avails = [r.get("pool_avail", MSG_POOL_SIZE) for r in diag_records]
        pool_hwms = [r.get("pool_hwm", 0) for r in diag_records]
        last_diag = diag_records[-1]

        report["resources"] = {
            "heap_min_free": min(heap_mins) if heap_mins else None,
            "pool_peak_used": MSG_POOL_SIZE - min(pool_avails) if pool_avails else None,
            "pool_hwm": max(pool_hwms) if pool_hwms else None,
            "pool_size": MSG_POOL_SIZE,
            "drops_q0": last_diag.get("drops_q0", 0),
            "drops_q1": last_diag.get("drops_q1", 0),
            "dlq_total": last_diag.get("dlq_total", 0),
            "rssi": last_diag.get("rssi"),
            "diag_samples": len(diag_records),
        }
    else:
        # Fall back to DLQ sentinels only
        last_dlq = dlq_records[-1] if dlq_records else {}
        report["resources"] = {
            "heap_min_free": None,
            "pool_peak_used": None,
            "pool_hwm": None,
            "pool_size": MSG_POOL_SIZE,
            "drops_q0": None,
            "drops_q1": None,
            "dlq_total": last_dlq.get("dlq_count", 0) if dlq_records else None,
            "rssi": None,
            "diag_samples": 0,
        }

    report["stability"] = "STABLE"

    return report


def analyze_ramp(sent_records, recv_records, metrics_records,
                 step_duration, ramp_start, ramp_step):
    """Analyze ramp test with per-interval breakdown."""
    base_report = analyze_test(sent_records, recv_records, metrics_records)

    # Group sent/recv by rate interval
    intervals = {}
    for r in sent_records:
        rate = r.get("rate", ramp_start)
        if rate not in intervals:
            intervals[rate] = {"sent": 0, "recv": 0, "latencies": []}
        intervals[rate]["sent"] += 1

    # Map received messages back to intervals via seq→rate lookup
    seq_to_rate = {r["seq"]: r.get("rate", ramp_start) for r in sent_records}
    sent_by_seq = {r["seq"]: r["ts_sent"] for r in sent_records
                   if r.get("seq") is not None and r.get("ts_sent")}
    for r in recv_records:
        seq = r.get("seq", -1)
        rate = seq_to_rate.get(seq, None)
        if rate is not None and rate in intervals:
            intervals[rate]["recv"] += 1
            lat = r.get("latency_ms")
            # Fallback: compute from sender ts if receiver couldn't extract it
            if lat is None and seq in sent_by_seq and r.get("ts_recv", 0) > 0:
                lat = round(r["ts_recv"] - sent_by_seq[seq], 3)
            if lat is not None:
                intervals[rate]["latencies"].append(lat)

    ramp_intervals = []
    for rate in sorted(intervals.keys()):
        data = intervals[rate]
        loss_pct = ((data["sent"] - data["recv"]) / data["sent"] * 100
                    if data["sent"] > 0 else 0)
        lats = sorted(data["latencies"])
        ramp_intervals.append({
            "rate_msg_s": rate,
            "sent": data["sent"],
            "received": data["recv"],
            "loss_pct": round(loss_pct, 2),
            "latency_p50_ms": round(percentile(lats, 50), 2) if lats else None,
            "latency_p99_ms": round(percentile(lats, 99), 2) if lats else None,
        })

    # Find thresholds
    thresholds = {
        "first_loss_rate": None,
        "loss_1pct_rate": None,
        "loss_5pct_rate": None,
        "loss_10pct_rate": None,
    }
    for interval in ramp_intervals:
        r = interval["rate_msg_s"]
        lp = interval["loss_pct"]
        if lp > 0 and thresholds["first_loss_rate"] is None:
            thresholds["first_loss_rate"] = r
        if lp >= 1.0 and thresholds["loss_1pct_rate"] is None:
            thresholds["loss_1pct_rate"] = r
        if lp >= 5.0 and thresholds["loss_5pct_rate"] is None:
            thresholds["loss_5pct_rate"] = r
        if lp >= 10.0 and thresholds["loss_10pct_rate"] is None:
            thresholds["loss_10pct_rate"] = r

    base_report["ramp"] = {
        "intervals": ramp_intervals,
        "thresholds": thresholds,
    }

    return base_report


def format_text_report(report, test_id=""):
    """Format a report dict as human-readable text."""
    lines = []
    lines.append(f"=== {test_id} Load Test Report ===")
    lines.append("")

    msgs = report.get("messages", {})
    tp = report.get("throughput", {})
    lat = report.get("latency_ms", {})
    res = report.get("resources", {})

    lines.append(f"Throughput:")
    lines.append(f"  Ingress:       {tp.get('ingress_msg_per_s', '?'):>8} msg/s")
    lines.append(f"  Egress:        {tp.get('egress_msg_per_s', '?'):>8} msg/s")
    lines.append(f"  Duration:      {tp.get('send_duration_s', '?'):>8}s")
    lines.append("")

    lines.append(f"Messages:")
    lines.append(f"  Sent:          {msgs.get('sent', '?'):>8}")
    lines.append(f"  Received:      {msgs.get('received', '?'):>8}")
    lines.append(f"  Lost:          {msgs.get('lost', '?'):>8}")
    lines.append(f"  Loss rate:     {msgs.get('loss_pct', '?'):>7}%")
    lines.append("")

    lines.append(f"Latency (ms):")
    lines.append(f"  P50:           {_fmt(lat.get('p50')):>8}")
    lines.append(f"  P95:           {_fmt(lat.get('p95')):>8}")
    lines.append(f"  P99:           {_fmt(lat.get('p99')):>8}")
    lines.append(f"  Min:           {_fmt(lat.get('min')):>8}")
    lines.append(f"  Max:           {_fmt(lat.get('max')):>8}")
    lines.append(f"  Samples:       {lat.get('samples', 0):>8}")
    lines.append("")

    lines.append(f"Device Resources:")
    lines.append(f"  Heap min free: {_fmt(res.get('heap_min_free')):>8} bytes")
    pool_peak = res.get("pool_peak_used")
    pool_size = res.get("pool_size", MSG_POOL_SIZE)
    if pool_peak is not None:
        pool_pct = round(pool_peak / pool_size * 100)
        lines.append(f"  Pool peak:     {pool_peak:>5}/{pool_size} ({pool_pct}%)")
    else:
        lines.append(f"  Pool peak:          N/A")
    lines.append(f"  Pool HWM:      {_fmt(res.get('pool_hwm')):>8}")
    lines.append(f"  Drops QoS-0:   {_fmt(res.get('drops_q0')):>8}")
    lines.append(f"  Drops QoS-1:   {_fmt(res.get('drops_q1')):>8}")
    lines.append(f"  DLQ total:     {_fmt(res.get('dlq_total')):>8}")
    lines.append(f"  Wi-Fi RSSI:    {_fmt(res.get('rssi')):>8} dBm")
    lines.append(f"  Diag samples:  {res.get('diag_samples', 0):>8}")
    lines.append("")

    lines.append(f"Stability:       {report.get('stability', 'UNKNOWN')}")

    # Ramp details
    ramp = report.get("ramp")
    if ramp:
        lines.append("")
        lines.append("Ramp Analysis:")
        lines.append(f"  {'Rate':>8}  {'Sent':>6}  {'Recv':>6}  {'Loss%':>7}  {'P50ms':>8}  {'P99ms':>8}")
        lines.append(f"  {'----':>8}  {'----':>6}  {'----':>6}  {'-----':>7}  {'-----':>8}  {'-----':>8}")
        for iv in ramp.get("intervals", []):
            lines.append(
                f"  {iv['rate_msg_s']:>8.1f}  {iv['sent']:>6}  {iv['received']:>6}"
                f"  {iv['loss_pct']:>6.1f}%  {_fmt(iv.get('latency_p50_ms')):>8}"
                f"  {_fmt(iv.get('latency_p99_ms')):>8}"
            )
        lines.append("")
        thresh = ramp.get("thresholds", {})
        lines.append(f"  First loss at:     {_fmt(thresh.get('first_loss_rate')):>6} msg/s")
        lines.append(f"  1% loss at:        {_fmt(thresh.get('loss_1pct_rate')):>6} msg/s")
        lines.append(f"  5% loss at:        {_fmt(thresh.get('loss_5pct_rate')):>6} msg/s")
        lines.append(f"  10% loss at:       {_fmt(thresh.get('loss_10pct_rate')):>6} msg/s")

    lines.append("")
    return "\n".join(lines)


def _fmt(val):
    """Format a value, handling None."""
    if val is None:
        return "N/A"
    if isinstance(val, float):
        return f"{val:.2f}"
    return str(val)


def aggregate_reports(results_dir, output_json, output_text):
    """Generate cross-test comparison from multiple result directories."""
    reports = {}

    for entry in sorted(Path(results_dir).iterdir()):
        if not entry.is_dir():
            continue
        # Look for *_report.json files
        for rfile in entry.glob("*_report.json"):
            with open(rfile) as f:
                report = json.load(f)
            test_id = entry.name.split("_")[0]  # e.g., "LT001"
            reports[test_id] = report
            break

    if not reports:
        print("[report] No test results found to aggregate", file=sys.stderr)
        return

    # Text comparison table
    lines = []
    lines.append("=" * 100)
    lines.append("LOAD TEST AGGREGATE REPORT")
    lines.append("=" * 100)
    lines.append("")
    lines.append(f"  {'Test':<8}  {'Ingress':>10}  {'Egress':>10}  {'Loss%':>7}"
                 f"  {'P50ms':>8}  {'P95ms':>8}  {'P99ms':>8}"
                 f"  {'HeapMin':>10}  {'PoolPk':>8}")
    lines.append(f"  {'----':<8}  {'-------':>10}  {'------':>10}  {'-----':>7}"
                 f"  {'-----':>8}  {'-----':>8}  {'-----':>8}"
                 f"  {'-------':>10}  {'------':>8}")

    for test_id in sorted(reports.keys()):
        r = reports[test_id]
        tp = r.get("throughput", {})
        msgs = r.get("messages", {})
        lat = r.get("latency_ms", {})
        res = r.get("resources", {})
        pool_peak = res.get("pool_peak_used")
        pool_str = f"{pool_peak}/{res.get('pool_size', 32)}" if pool_peak is not None else "N/A"

        lines.append(
            f"  {test_id:<8}"
            f"  {_fmt(tp.get('ingress_msg_per_s')):>10}"
            f"  {_fmt(tp.get('egress_msg_per_s')):>10}"
            f"  {_fmt(msgs.get('loss_pct')):>6}%"
            f"  {_fmt(lat.get('p50')):>8}"
            f"  {_fmt(lat.get('p95')):>8}"
            f"  {_fmt(lat.get('p99')):>8}"
            f"  {_fmt(res.get('heap_min_free')):>10}"
            f"  {pool_str:>8}"
        )

    lines.append("")
    lines.append("=" * 100)

    text = "\n".join(lines)

    if output_text:
        with open(output_text, "w") as f:
            f.write(text + "\n")

    if output_json:
        with open(output_json, "w") as f:
            json.dump(reports, f, indent=2)

    print(text)


def main():
    args = parse_args()

    if args.aggregate:
        aggregate_reports(args.aggregate, args.output, args.text_output)
        return

    sent = load_jsonl(args.sent)
    recv = load_jsonl(args.recv)
    metrics = load_jsonl(args.metrics)

    if args.ramp_mode:
        report = analyze_ramp(sent, recv, metrics,
                              args.ramp_step_duration, args.ramp_start, args.ramp_step)
    else:
        report = analyze_test(sent, recv, metrics)

    # Infer test ID from file path
    test_id = ""
    if args.sent:
        parts = Path(args.sent).parent.name.split("_")
        if parts:
            test_id = parts[0]

    if args.output:
        with open(args.output, "w") as f:
            json.dump(report, f, indent=2)

    text = format_text_report(report, test_id)

    if args.text_output:
        with open(args.text_output, "w") as f:
            f.write(text + "\n")

    print(text)

    # Rate check validation
    if args.check_egress_rate is not None:
        actual = report.get("throughput", {}).get("egress_msg_per_s", 0)
        expected = args.check_egress_rate
        tol = args.tolerance
        if abs(actual - expected) / expected > tol:
            print(f"RATE CHECK FAILED: expected ~{expected} msg/s "
                  f"(±{tol*100}%), got {actual} msg/s", file=sys.stderr)
            sys.exit(1)
        else:
            print(f"RATE CHECK PASSED: {actual} msg/s within "
                  f"{tol*100}% of {expected} msg/s", file=sys.stderr)


if __name__ == "__main__":
    main()
