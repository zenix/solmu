#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST007 — mqtt_sub → change_detect(field=value, delta=5.0) → mqtt_pub
# Sequence:
#   value=10  → first value, always passes
#   value=12  → change=2 < delta(5) → suppressed
#   value=20  → change=10 >= delta(5) → passes
# Expected: 2 egress messages, DLQ count = 1.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST007"
INGRESS="gw/st007/in"
EGRESS="gw/st007/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST007_change_detect.json"

EGRESS_FILE="${SYSTEST_TMP}/st007_egress.txt"
: > "$EGRESS_FILE"
mosquitto_sub -h "$MQTT_HOST" -p "$MQTT_PORT" -t "$EGRESS" \
              -C 2 -W "$MQTT_RESULT_TIMEOUT" >> "$EGRESS_FILE" 2>/dev/null &
MQTT_SUB_PID=$!
echo "$MQTT_SUB_PID" >> "${SYSTEST_TMP}/mqtt_sub_pids.txt"
# Wait for device ingress subscription before publishing so no messages are lost.
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"

mqtt_publish "$INGRESS" '{"value":10}'
sleep 0.5
mqtt_publish "$INGRESS" '{"value":12}'
sleep 0.5
mqtt_publish "$INGRESS" '{"value":20}'

wait "$MQTT_SUB_PID" 2>/dev/null || true
MQTT_SUB_PID=""

received=$(wc -l < "$EGRESS_FILE" | tr -d ' ')
log_info "Egress messages received: $received (expected 2)"

[ "$received" -eq 2 ] \
    || systest_fail "$TEST_ID" "Expected 2 egress messages (first+changed), got $received"

assert_dlq_count 1 "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Expected DLQ count=1 for within-deadband message"

systest_pass "$TEST_ID"
