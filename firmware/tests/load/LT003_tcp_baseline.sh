#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT003 — tcp_listen → tcp_send (raw TCP baseline)
# Flash-mode only: requires host→device and device→host TCP connections.
# Measures raw TCP throughput without protocol overhead.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT003"
RATE="${LOAD_RATE_MSG_S}"

if [ "${RUN_MODE:-flash}" != "flash" ]; then
    printf "${_YLW}SKIP${_RST} %s — requires --flash mode (TCP needs host→device)\n" "$TEST_ID"
    exit 0
fi

trap loadtest_teardown EXIT

# TCP-only pipeline — skip wait_firmware_ready (which waits 45s for MQTT broker).
LOAD_NO_MQTT_WAIT=1
loadtest_setup "LT003_tcp_baseline.json" "$TEST_ID"
log_info "Waiting for [SYSTEST] pipeline ready (timeout 90s)..."
wait_serial "\[SYSTEST\] pipeline ready" 90 || loadtest_fail "$TEST_ID" "Pipeline did not start"
sleep 1
log_info "Firmware ready"

# Get device IP
DEVICE_IP=""
for i in $(seq 1 30); do
    DEVICE_IP=$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || true)
    [ -n "$DEVICE_IP" ] && break
    sleep 1
done
if [ -z "$DEVICE_IP" ]; then
    loadtest_fail "$TEST_ID" "Could not detect device IP"
fi

# Single TCP receiver for the entire test (warmup + sustained + drain)
TOTAL_DURATION=$((LOAD_WARMUP_S + LOAD_DURATION_S + LOAD_DRAIN_S + 30))
python3 "${LOAD_TOOLS}/tcp_receiver.py" \
    --port 9001 \
    --output "${LOAD_RESULT_DIR}/all_recv.jsonl" \
    --duration "$TOTAL_DURATION" &
TCP_RECV_PID=$!
LOAD_RECV_PID=$TCP_RECV_PID  # teardown cleanup
wait_for_device_port "$DEVICE_IP" 9000

# Warmup
log_info "TCP warmup: 2 msg/s for ${LOAD_WARMUP_S}s"
python3 "${LOAD_TOOLS}/tcp_sender.py" \
    --host "$DEVICE_IP" --port 9000 \
    --rate 2 --duration "$LOAD_WARMUP_S" \
    > "${LOAD_RESULT_DIR}/warmup_sender.log" 2>&1
sleep 2

# Mark sustained phase start
SUSTAINED_START_MS=$(python3 -c "import time; print(int(time.time()*1000))")

# Sustained load
log_info "TCP load: ${RATE} msg/s for ${LOAD_DURATION_S}s"
python3 "${LOAD_TOOLS}/tcp_sender.py" \
    --host "$DEVICE_IP" --port 9000 \
    --rate "$RATE" --duration "$LOAD_DURATION_S" \
    --output "${LOAD_RESULT_DIR}/sustained_sent.jsonl" \
    > "${LOAD_RESULT_DIR}/sustained_sender.log" 2>&1

sleep "$LOAD_DRAIN_S"

# Stop TCP receiver and let it write output
kill "$TCP_RECV_PID" 2>/dev/null || true
wait "$TCP_RECV_PID" 2>/dev/null || true

# Filter out warmup messages: keep only records with ts_recv >= sustained start
python3 -c "
import json, sys
start = $SUSTAINED_START_MS
with open('${LOAD_RESULT_DIR}/all_recv.jsonl') as f, \
     open('${LOAD_RESULT_DIR}/sustained_recv.jsonl', 'w') as out:
    for line in f:
        r = json.loads(line)
        if r.get('ts_recv', 0) >= start:
            out.write(line)
"

# Count results
sent_count=$(wc -l < "${LOAD_RESULT_DIR}/sustained_sent.jsonl" 2>/dev/null || echo 0)
recv_count=0
if [ -f "${LOAD_RESULT_DIR}/sustained_recv.jsonl" ]; then
    recv_count=$(wc -l < "${LOAD_RESULT_DIR}/sustained_recv.jsonl" || echo 0)
fi
log_info "TCP: sent=$sent_count recv=$recv_count"

# Generate report (sustained_recv.jsonl has ts_recv + latency_ms per message)
compute_metrics "sustained" || true

if [ "$recv_count" -eq 0 ]; then
    loadtest_fail "$TEST_ID" "0 TCP messages received"
fi
loadtest_pass "$TEST_ID"
