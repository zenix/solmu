#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT011 — mqtt_sub → nanopb_encode → mqtt_pub
# JSON→TLV binary serialization. Measures encoding overhead.
# Note: egress payload is binary TLV, so latency measurement from payload
# timestamps won't work. We rely on message counting + device metrics.
# Does NOT use run_load_phase because filter_warmup_bleed removes binary
# records (ts_sent=0 after failed JSON parse).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT011"
INGRESS_TOPIC="gw/lt011/in"
EGRESS_TOPIC="gw/lt011/out"
RATE="${LOAD_RATE_MSG_S}"

trap loadtest_teardown EXIT

loadtest_setup "LT011_nanopb_encode.json" "$TEST_ID"
wait_firmware_ready

run_warmup "$INGRESS_TOPIC" 2 "$LOAD_WARMUP_S"

# Start MQTT receiver AFTER warmup — binary TLV payloads can't be filtered
# by filter_warmup_bleed (ts_sent=0), so we avoid capturing warmup messages.
local_recv_dur=$(( LOAD_DURATION_S + 30 ))
python3 "${LOAD_TOOLS}/mqtt_receiver.py" \
    --host "$MQTT_HOST" --port "$MQTT_PORT" \
    --topic "$EGRESS_TOPIC" \
    --output "${LOAD_RESULT_DIR}/sustained_recv.jsonl" \
    --duration "$local_recv_dur" \
    > "${LOAD_RESULT_DIR}/receiver.log" 2>&1 &
LOAD_RECV_PID=$!
sleep 1

if ! kill -0 "$LOAD_RECV_PID" 2>/dev/null; then
    log_error "MQTT receiver died on startup — see ${LOAD_RESULT_DIR}/receiver.log"
    cat "${LOAD_RESULT_DIR}/receiver.log" >&2 2>/dev/null || true
    loadtest_fail "$TEST_ID" "MQTT receiver crashed (missing paho-mqtt?)"
fi

# Sustained load
log_info "Load: ${RATE} msg/s for ${LOAD_DURATION_S}s (egress is binary TLV)"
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

# Skip filter_warmup_bleed — binary TLV payloads have ts_sent=0, filter
# would remove every record. Count-based validation is sufficient.
compute_metrics "sustained"

log_info "LT011: egress is binary TLV — latency stats will show N/A (expected)"
validate_load_results "sustained" || loadtest_fail "$TEST_ID" "result validation failed"
loadtest_pass "$TEST_ID"
