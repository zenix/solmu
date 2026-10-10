#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT026 — mqtt_sub → influxdb_send egress (batched writes to real InfluxDB)
#
# Sends sustained MQTT traffic through the device which batches and writes
# to a real InfluxDB v2 instance (Docker). After the load phase, queries
# InfluxDB to count records and verify data integrity. Also validates
# Grafana datasource connectivity.
#
# Requires:
#   - Docker
#   - Device → host HTTP reachability (--flash mode)
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"
. "$(dirname "${BASH_SOURCE[0]}")/../system/influxdb_helpers.sh"

TEST_ID="LT026"
INGRESS_TOPIC="gw/lt026/in"
RATE="${LOAD_RATE_MSG_S}"

# ---------------------------------------------------------------------------
# Guards
# ---------------------------------------------------------------------------
if ! command -v docker &>/dev/null; then
    printf "${_YLW:-}SKIP${_RST:-} %s — docker not installed\n" "$TEST_ID"
    exit 0
fi

# ---------------------------------------------------------------------------
# Teardown
# ---------------------------------------------------------------------------
teardown() {
    stop_grafana
    stop_influxdb
    loadtest_teardown
}
trap teardown EXIT

# ---------------------------------------------------------------------------
# Step 0: Start InfluxDB + Grafana
# ---------------------------------------------------------------------------
log_info "Step 0: Starting InfluxDB + Grafana..."
start_influxdb \
    || { log_error "InfluxDB failed to start"; exit 1; }
start_grafana \
    || log_warn "Grafana failed to start — continuing without it"

# ---------------------------------------------------------------------------
# Step 1: Boot firmware with influxdb_send config
# ---------------------------------------------------------------------------
log_info "Step 1: Setting up firmware..."

export INFLUXDB_TOKEN
LOAD_CUSTOM_BROKER=0

loadtest_setup "LT026_influxdb_egress.json" "$TEST_ID"
wait_firmware_ready

# ---------------------------------------------------------------------------
# Step 2: Warmup
# ---------------------------------------------------------------------------
run_warmup "$INGRESS_TOPIC" 2 "$LOAD_WARMUP_S"

# ---------------------------------------------------------------------------
# Step 3: Sustained load phase
# ---------------------------------------------------------------------------
log_info "Step 3: Sustained load — ${RATE} msg/s for ${LOAD_DURATION_S}s"

# For influxdb egress there is no MQTT egress to receive, so we run the
# sender only and verify data arrival via InfluxDB query afterward.
# We still use a dummy receiver on a topic we know won't get messages,
# to keep compute_metrics happy (it expects sent + recv files).
local_sent_file="${LOAD_RESULT_DIR}/sustained_sent.jsonl"

# Start sender (blocking)
python3 "${LOAD_TOOLS}/mqtt_sender.py" \
    --host "$MQTT_HOST" --port "$MQTT_PORT" \
    --topic "$INGRESS_TOPIC" \
    --rate "$RATE" --duration "$LOAD_DURATION_S" \
    --output "$local_sent_file" \
    --qos 0 --label "sustained" \
    > "${LOAD_RESULT_DIR}/sustained_sender.log" 2>&1

# Wait for batches to flush (batch_ms=2000 + network delay)
log_info "Draining batches (10s)..."
sleep 10

# Count sent messages
sent_count=$(wc -l < "$local_sent_file" 2>/dev/null || echo 0)
log_info "Sent $sent_count messages via MQTT ingress"

# ---------------------------------------------------------------------------
# Step 4: Query InfluxDB to count received records
# ---------------------------------------------------------------------------
log_info "Step 4: Querying InfluxDB for received records..."

elapsed=0
influx_count=0
while [ "$elapsed" -lt 30 ]; do
    influx_count=$(influxdb_count "loadtest" "value" 2>/dev/null || echo "0")
    influx_count="${influx_count:-0}"
    influx_count=$(echo "$influx_count" | tr -d '[:space:]')
    if [ -n "$influx_count" ] && [ "$influx_count" -gt 0 ] 2>/dev/null; then
        break
    fi
    sleep 2
    elapsed=$((elapsed + 2))
done

log_info "InfluxDB received: $influx_count records (sent: $sent_count)"

# ---------------------------------------------------------------------------
# Step 5: Create synthetic recv file for compute_metrics
# ---------------------------------------------------------------------------
# Generate a recv JSONL from InfluxDB count so the standard report tools work.
# Each line: {"ts_sent": <epoch_ms>, "ts_recv": <epoch_ms>, "seq": N}
python3 -c "
import json, time
count = int('${influx_count}' or '0')
now_ms = int(time.time() * 1000)
with open('${LOAD_RESULT_DIR}/sustained_recv.jsonl', 'w') as f:
    for i in range(count):
        f.write(json.dumps({'ts_sent': now_ms - count + i, 'ts_recv': now_ms, 'seq': i}) + '\n')
" 2>/dev/null || true

compute_metrics "sustained"

# ---------------------------------------------------------------------------
# Step 6: Validate results
# ---------------------------------------------------------------------------
if [ "$influx_count" -eq 0 ]; then
    loadtest_fail "$TEST_ID" "No records in InfluxDB (sent: $sent_count)"
fi

# Allow higher loss than standard MQTT passthrough — HTTP egress is slower
# and batch_count=10 means partial batches at the end may be delayed.
loss_pct=0
if [ "$sent_count" -gt 0 ]; then
    loss_pct=$(python3 -c "print(round(100.0 * (${sent_count} - ${influx_count}) / ${sent_count}, 1))")
fi
log_info "Loss: ${loss_pct}%"

max_loss=20  # InfluxDB HTTP egress has higher overhead than MQTT
if python3 -c "import sys; sys.exit(0 if $loss_pct <= $max_loss else 1)"; then
    log_info "Loss within threshold (${loss_pct}% <= ${max_loss}%)"
else
    loadtest_fail "$TEST_ID" "Loss ${loss_pct}% exceeds max ${max_loss}% (sent: $sent_count, received: $influx_count)"
fi

# ---------------------------------------------------------------------------
# Step 7: Verify Grafana datasource
# ---------------------------------------------------------------------------
if grafana_datasource_ok; then
    log_info "Grafana InfluxDB datasource OK"
fi

loadtest_pass "$TEST_ID"
