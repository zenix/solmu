#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT023 — http_listen with userpass auth → mqtt_pub
#
# Baseline: LT002 (unauthenticated HTTP ingress).
# Measures throughput/latency overhead of HTTP Basic auth with userpass
# method.  Each request sends Authorization: Basic base64(loadtest:loadpass).
#
# Pass criteria: max 5% message loss (same as LT002).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT023"
EGRESS_TOPIC="gw/lt023/out"
# HTTP is inherently slower than MQTT — ESP-IDF httpd is single-threaded.
RATE="${LT023_RATE:-3}"

if [ "${RUN_MODE:-flash}" != "flash" ]; then
    printf "${_YLW}SKIP${_RST} %s — requires --flash mode (http_listen needs host→device)\n" "$TEST_ID"
    exit 0
fi

trap loadtest_teardown EXIT

loadtest_setup "LT023_http_auth_userpass.json" "$TEST_ID"
wait_firmware_ready

# Get device IP from serial log
DEVICE_IP=""
for i in $(seq 1 30); do
    DEVICE_IP=$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || true)
    [ -n "$DEVICE_IP" ] && break
    sleep 1
done
if [ -z "$DEVICE_IP" ]; then
    loadtest_fail "$TEST_ID" "Could not detect device IP"
fi
wait_for_device_port "$DEVICE_IP" 8080

# Start MQTT receiver for egress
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

# Warmup via HTTP with Basic auth
log_info "HTTP warmup: 1 req/s for ${LOAD_WARMUP_S}s (userpass auth)"
python3 "${LOAD_TOOLS}/http_sender.py" \
    --url "http://${DEVICE_IP}:8080/data" \
    --device-id "loadtest" \
    --auth-basic "loadtest:loadpass" \
    --rate 1 --duration "$LOAD_WARMUP_S" \
    > "${LOAD_RESULT_DIR}/warmup_sender.log" 2>&1
sleep 2

# Sustained load with Basic auth
log_info "HTTP load: ${RATE} req/s for ${LOAD_DURATION_S}s (userpass auth)"
python3 "${LOAD_TOOLS}/http_sender.py" \
    --url "http://${DEVICE_IP}:8080/data" \
    --device-id "loadtest" \
    --auth-basic "loadtest:loadpass" \
    --rate "$RATE" --duration "$LOAD_DURATION_S" \
    --output "${LOAD_RESULT_DIR}/sustained_sent.jsonl" \
    > "${LOAD_RESULT_DIR}/sustained_sender.log" 2>&1

sleep "$LOAD_DRAIN_S"
kill "$LOAD_RECV_PID" 2>/dev/null || true
wait "$LOAD_RECV_PID" 2>/dev/null || true
LOAD_RECV_PID=""

filter_warmup_bleed "${LOAD_RESULT_DIR}/sustained_sent.jsonl" "${LOAD_RESULT_DIR}/sustained_recv.jsonl"
compute_metrics "sustained"
validate_load_results "sustained" || loadtest_fail "$TEST_ID" "result validation failed"
loadtest_pass "$TEST_ID"
