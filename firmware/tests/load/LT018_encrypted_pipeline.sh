#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT018_encrypted_pipeline — mqtt_sub ($encrypt: PSK credential) → mqtt_pub
# Validates that $encrypt: prefixed credentials in the pipeline config do not
# impose per-message overhead: decryption happens once at boot during NVS load,
# not on each message.  Throughput should be within 10% of the LT001 baseline.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT018_encrypted_pipeline"
INGRESS_TOPIC="load/encrypt/in"
EGRESS_TOPIC="load/encrypt/out"
RATE="${LOAD_RATE_MSG_S}"

# Baseline throughput reference from LT001 (msgs/s).  Override via environment
# if your hardware was calibrated differently.
BASELINE_RATE="${LT_ENC_BASELINE_RATE:-${LOAD_RATE_MSG_S}}"

# Maximum allowed throughput degradation vs baseline (10%).
MAX_DEGRADATION_PCT="${LT_ENC_MAX_DEGRADATION_PCT:-10}"

trap loadtest_teardown EXIT

loadtest_setup "LT018_encrypted_pipeline.json" "$TEST_ID"
wait_firmware_ready

run_warmup "$INGRESS_TOPIC" 2 "$LOAD_WARMUP_S"
run_load_phase "$INGRESS_TOPIC" "$EGRESS_TOPIC" "$RATE" "$LOAD_DURATION_S" "sustained"
compute_metrics "sustained"

# ---- Basic loss validation (default 5% max loss) ----
validate_load_results "sustained" || loadtest_fail "$TEST_ID" "result validation failed"

# ---- Throughput comparison against baseline ----
REPORT_JSON="${LOAD_RESULT_DIR}/sustained_report.json"

if [ -f "$REPORT_JSON" ]; then
    python3 - <<PYEOF
import json, sys

with open("${REPORT_JSON}") as f:
    report = json.load(f)

tput = report.get("throughput", {}).get("egress_msg_per_s", 0.0)
baseline = float("${BASELINE_RATE}")
max_deg = float("${MAX_DEGRADATION_PCT}")

loss_pct = report.get("messages", {}).get("loss_pct", 0.0)
sent     = report.get("messages", {}).get("sent", 0)
recv     = report.get("messages", {}).get("received", 0)
p50  = report.get("latency_ms", {}).get("p50",  0.0)
p95  = report.get("latency_ms", {}).get("p95",  0.0)
p99  = report.get("latency_ms", {}).get("p99",  0.0)

print("")
print("=== LT018_encrypted_pipeline Results ===")
print(f"  Sent:         {sent}")
print(f"  Received:     {recv}")
print(f"  Loss:         {loss_pct:.1f}%")
print(f"  Throughput:   {tput:.2f} msg/s  (baseline ref: {baseline:.2f} msg/s)")
print(f"  Latency p50:  {p50:.1f} ms")
print(f"  Latency p95:  {p95:.1f} ms")
print(f"  Latency p99:  {p99:.1f} ms")
print("======================================")

if baseline > 0:
    degradation = (baseline - tput) / baseline * 100
    if degradation > max_deg:
        print(
            f"FAIL: throughput {tput:.2f} msg/s is {degradation:.1f}% below "
            f"baseline {baseline:.2f} msg/s (max allowed: {max_deg:.0f}%)",
            file=sys.stderr,
        )
        sys.exit(1)
    else:
        print(f"  Throughput degradation vs baseline: {degradation:.1f}%  [OK]")
PYEOF
    rc=$?
    if [ "$rc" -ne 0 ]; then
        loadtest_fail "$TEST_ID" "throughput degradation exceeds ${MAX_DEGRADATION_PCT}% vs baseline"
    fi
fi

log_warn "LT018_encrypted_pipeline: \$encrypt: credentials are decrypted once at boot — no per-message overhead expected"
loadtest_pass "$TEST_ID"
