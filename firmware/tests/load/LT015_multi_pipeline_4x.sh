#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT015 — 3 concurrent mqtt_sub → range_check → mqtt_pub pipelines
# Tests shared message pool contention and FreeRTOS scheduler fairness.
# Each pipeline gets RATE/3 msg/s; total ingress = RATE msg/s.
#
# NOTE: Reduced from 4 to 3 pipelines (6 vs 8 MQTT connections) to fit
# within ESP32-C6 heap when BLE (NimBLE) is compiled in.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT015"
NUM_PIPES=3
RATE="${LOAD_RATE_MSG_S}"
PER_PIPE_RATE=$(python3 -c "print(max(1, $RATE // $NUM_PIPES))")
RECV_PIDS=()

lt015_teardown() {
    for pid in "${RECV_PIDS[@]}"; do
        kill "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    done
    RECV_PIDS=()
    loadtest_teardown
}
trap lt015_teardown EXIT

loadtest_setup "LT015_multi_pipeline_4x.json" "$TEST_ID"
wait_firmware_ready

# Wait for all mqtt_sub pipelines to confirm subscription
log_info "Waiting for all ${NUM_PIPES} ingress subscriptions..."
sub_elapsed=0
sub_timeout=30
while [ "$sub_elapsed" -lt "$sub_timeout" ]; do
    sub_count=$(grep -c "\[SYSTEST\] ingress subscribed" "$SERIAL_LOG" 2>/dev/null || echo 0)
    if [ "$sub_count" -ge "$NUM_PIPES" ]; then
        log_info "All ${NUM_PIPES} ingress subscriptions confirmed"
        break
    fi
    sleep 1
    sub_elapsed=$((sub_elapsed + 1))
done
if [ "$sub_elapsed" -ge "$sub_timeout" ]; then
    sub_count=$(grep -c "\[SYSTEST\] ingress subscribed" "$SERIAL_LOG" 2>/dev/null || echo 0)
    log_warn "Only ${sub_count}/${NUM_PIPES} ingress subscriptions after ${sub_timeout}s"
fi

# Start receivers (one per pipeline egress topic)
local_recv_dur=$(( LOAD_DURATION_S + LOAD_WARMUP_S + 30 ))
for i in $(seq 1 $NUM_PIPES); do
    python3 "${LOAD_TOOLS}/mqtt_receiver.py" \
        --host "$MQTT_HOST" --port "$MQTT_PORT" \
        --topic "gw/lt015/p${i}/out" \
        --output "${LOAD_RESULT_DIR}/p${i}_recv.jsonl" \
        --duration "$local_recv_dur" \
        > "${LOAD_RESULT_DIR}/p${i}_receiver.log" 2>&1 &
    RECV_PIDS+=($!)
done
sleep 1

# Verify all receivers are alive
for idx in "${!RECV_PIDS[@]}"; do
    if ! kill -0 "${RECV_PIDS[$idx]}" 2>/dev/null; then
        log_error "MQTT receiver p$((idx+1)) died on startup"
        cat "${LOAD_RESULT_DIR}/p$((idx+1))_receiver.log" >&2 2>/dev/null || true
        loadtest_fail "$TEST_ID" "MQTT receiver crashed (missing paho-mqtt?)"
    fi
done

# Warmup all pipelines
WARMUP_PIDS=()
for i in $(seq 1 $NUM_PIPES); do
    python3 "${LOAD_TOOLS}/mqtt_sender.py" \
        --host "$MQTT_HOST" --port "$MQTT_PORT" \
        --topic "gw/lt015/p${i}/in" \
        --rate 1 --duration "$LOAD_WARMUP_S" \
        --qos 0 --label "warmup_p${i}" \
        > "${LOAD_RESULT_DIR}/warmup_p${i}.log" 2>&1 &
    WARMUP_PIDS+=($!)
done
for pid in "${WARMUP_PIDS[@]}"; do wait "$pid"; done
sleep 2

# Launch senders in parallel
log_info "Multi-pipeline load: ${NUM_PIPES} × ${PER_PIPE_RATE} msg/s for ${LOAD_DURATION_S}s"
SENDER_PIDS=()
for i in $(seq 1 $NUM_PIPES); do
    python3 "${LOAD_TOOLS}/mqtt_sender.py" \
        --host "$MQTT_HOST" --port "$MQTT_PORT" \
        --topic "gw/lt015/p${i}/in" \
        --rate "$PER_PIPE_RATE" --duration "$LOAD_DURATION_S" \
        --output "${LOAD_RESULT_DIR}/p${i}_sent.jsonl" \
        --qos 0 --label "p${i}" \
        > "${LOAD_RESULT_DIR}/p${i}_sender.log" 2>&1 &
    SENDER_PIDS+=($!)
done
for pid in "${SENDER_PIDS[@]}"; do wait "$pid"; done

sleep "$LOAD_DRAIN_S"

# Stop all receivers
for pid in "${RECV_PIDS[@]}"; do
    kill "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
done
LOAD_RECV_PID=""

# Merge all sent/recv files for aggregate report
cat "${LOAD_RESULT_DIR}"/p*_sent.jsonl > "${LOAD_RESULT_DIR}/sustained_sent.jsonl" 2>/dev/null || true
cat "${LOAD_RESULT_DIR}"/p*_recv.jsonl > "${LOAD_RESULT_DIR}/sustained_recv.jsonl" 2>/dev/null || true

filter_warmup_bleed "${LOAD_RESULT_DIR}/sustained_sent.jsonl" "${LOAD_RESULT_DIR}/sustained_recv.jsonl"

compute_metrics "sustained"

# Per-pipeline breakdown
for i in $(seq 1 $NUM_PIPES); do
    sent_n=$(wc -l < "${LOAD_RESULT_DIR}/p${i}_sent.jsonl" 2>/dev/null || echo 0)
    recv_n=$(wc -l < "${LOAD_RESULT_DIR}/p${i}_recv.jsonl" 2>/dev/null || echo 0)
    log_info "Pipeline p${i}: sent=$sent_n recv=$recv_n"
done

validate_load_results "sustained" || loadtest_fail "$TEST_ID" "result validation failed"
loadtest_pass "$TEST_ID"
