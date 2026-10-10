#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT014 — mqtt_sub → mqtt_pub + http_send + tcp_send (3-way fan-out)
# Flash-mode only: requires host-side HTTP and TCP receivers.
# Measures fan-out overhead and per-egress delivery rate.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT014"
INGRESS_TOPIC="gw/lt014/in"
MQTT_EGRESS_TOPIC="gw/lt014/out/mqtt"
RATE="${LOAD_RATE_MSG_S}"

if [ "${RUN_MODE:-flash}" != "flash" ]; then
    printf "${_YLW}SKIP${_RST} %s — requires --flash mode (http_send/tcp_send need host receivers)\n" "$TEST_ID"
    exit 0
fi

trap loadtest_teardown EXIT

loadtest_setup "LT014_fanout_3way.json" "$TEST_ID"

# Start host-side receivers BEFORE wait_firmware_ready so tcp_send/http_send
# can connect as soon as the pipeline starts processing messages.
start_http_post_receiver 8090

start_tcp_listener 9001
TCP_RECV_FILE="${SYSTEST_TMP}/tcp_recv.txt"

wait_firmware_ready

# Start MQTT receiver for the MQTT egress
local_recv_dur=$(( LOAD_DURATION_S + LOAD_WARMUP_S + 30 ))
python3 "${LOAD_TOOLS}/mqtt_receiver.py" \
    --host "$MQTT_HOST" --port "$MQTT_PORT" \
    --topic "$MQTT_EGRESS_TOPIC" \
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

run_warmup "$INGRESS_TOPIC" 2 "$LOAD_WARMUP_S"

# Sustained load
log_info "Fan-out load: ${RATE} msg/s for ${LOAD_DURATION_S}s → MQTT + HTTP + TCP"
python3 "${LOAD_TOOLS}/mqtt_sender.py" \
    --host "$MQTT_HOST" --port "$MQTT_PORT" \
    --topic "$INGRESS_TOPIC" \
    --rate "$RATE" --duration "$LOAD_DURATION_S" \
    --output "${LOAD_RESULT_DIR}/sustained_sent.jsonl" \
    --qos 0 --label "sustained" \
    > "${LOAD_RESULT_DIR}/sustained_sender.log" 2>&1

sleep "$LOAD_DRAIN_S"
kill "$LOAD_RECV_PID" 2>/dev/null || true
wait "$LOAD_RECV_PID" 2>/dev/null || true
LOAD_RECV_PID=""

filter_warmup_bleed "${LOAD_RESULT_DIR}/sustained_sent.jsonl" "${LOAD_RESULT_DIR}/sustained_recv.jsonl"

# Report MQTT egress metrics
compute_metrics "sustained"

# Report counts for HTTP and TCP egress
# tcp_send.c sends raw payloads without newline separators, so wc -l
# returns 0.  Count JSON objects by looking for "seq": markers instead.
HTTP_BODY_FILE="${SYSTEST_TMP}/http_post_body_8090.txt"
if [ -f "$HTTP_BODY_FILE" ] && [ -s "$HTTP_BODY_FILE" ]; then
    http_count=$(grep -o '"seq"' "$HTTP_BODY_FILE" | wc -l)
    log_info "HTTP egress received: $http_count messages"
fi
if [ -f "$TCP_RECV_FILE" ] && [ -s "$TCP_RECV_FILE" ]; then
    tcp_count=$(grep -o '"seq"' "$TCP_RECV_FILE" | wc -l)
    log_info "TCP egress received: $tcp_count messages"
fi

validate_load_results "sustained" || loadtest_fail "$TEST_ID" "result validation failed"
loadtest_pass "$TEST_ID"
