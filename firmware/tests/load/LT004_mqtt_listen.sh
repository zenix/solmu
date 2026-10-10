#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT004 — mqtt_listen → mqtt_pub (embedded MQTT broker overhead)
# Flash-mode only: host connects as MQTT client to the device's embedded broker.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT004"
EGRESS_TOPIC="gw/lt004/out"
RATE="${LOAD_RATE_MSG_S}"

if [ "${RUN_MODE:-flash}" != "flash" ]; then
    printf "${_YLW}SKIP${_RST} %s — requires --flash mode (mqtt_listen needs host→device)\n" "$TEST_ID"
    exit 0
fi

trap loadtest_teardown EXIT

loadtest_setup "LT004_mqtt_listen.json" "$TEST_ID"
wait_firmware_ready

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
wait_for_device_port "$DEVICE_IP" 1884

# Start MQTT receiver for egress on local broker
local_recv_dur=$(( LOAD_DURATION_S + LOAD_WARMUP_S + 30 ))
python3 "${LOAD_TOOLS}/mqtt_receiver.py" \
    --host "$MQTT_HOST" --port "$MQTT_PORT" \
    --topic "$EGRESS_TOPIC" \
    --output "${LOAD_RESULT_DIR}/sustained_recv.jsonl" \
    --duration "$local_recv_dur" \
    > "${LOAD_RESULT_DIR}/receiver.log" 2>&1 &
LOAD_RECV_PID=$!
sleep 1

# Verify receiver is alive
if ! kill -0 "$LOAD_RECV_PID" 2>/dev/null; then
    log_error "MQTT receiver died on startup — see ${LOAD_RESULT_DIR}/receiver.log"
    cat "${LOAD_RESULT_DIR}/receiver.log" >&2 2>/dev/null || true
    loadtest_fail "$TEST_ID" "MQTT receiver crashed (missing paho-mqtt?)"
fi

# Warmup: publish to device's embedded broker
run_warmup_to_device() {
    python3 "${LOAD_TOOLS}/mqtt_sender.py" \
        --host "$DEVICE_IP" --port 1884 \
        --topic "data" \
        --rate "$1" --duration "$2" \
        --qos 0 --label "warmup" \
        > "${LOAD_RESULT_DIR}/warmup_sender.log" 2>&1
}

log_info "Warmup: 2 msg/s for ${LOAD_WARMUP_S}s → device broker ${DEVICE_IP}:1884"
run_warmup_to_device 2 "$LOAD_WARMUP_S"
sleep 2

# Sustained load: send to device's embedded broker
log_info "Load: ${RATE} msg/s for ${LOAD_DURATION_S}s → device broker"
python3 "${LOAD_TOOLS}/mqtt_sender.py" \
    --host "$DEVICE_IP" --port 1884 \
    --topic "data" \
    --rate "$RATE" --duration "$LOAD_DURATION_S" \
    --output "${LOAD_RESULT_DIR}/sustained_sent.jsonl" \
    --qos 0 --label "sustained" \
    > "${LOAD_RESULT_DIR}/sustained_sender.log" 2>&1

sleep "$LOAD_DRAIN_S"
kill "$LOAD_RECV_PID" 2>/dev/null || true
wait "$LOAD_RECV_PID" 2>/dev/null || true
LOAD_RECV_PID=""

filter_warmup_bleed "${LOAD_RESULT_DIR}/sustained_sent.jsonl" "${LOAD_RESULT_DIR}/sustained_recv.jsonl"
compute_metrics "sustained"
validate_load_results "sustained" || loadtest_fail "$TEST_ID" "result validation failed"
loadtest_pass "$TEST_ID"
