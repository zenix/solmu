#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST005 — mqtt_sub → rate_limit(max_tokens=3, refill_ms=30000) → mqtt_pub
# Publishes 5 messages in rapid succession. The first 3 must pass; the last 2
# must be rate-limited (DLQ count = 2).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST005"
INGRESS="gw/st005/in"
EGRESS="gw/st005/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST005_rate_limit.json"

# Subscribe to capture all egress messages within a bounded window.
EGRESS_FILE="${SYSTEST_TMP}/st005_egress.txt"
: > "$EGRESS_FILE"
mosquitto_sub -h "$MQTT_HOST" -p "$MQTT_PORT" -t "$EGRESS" \
              -C 3 -W "$MQTT_RESULT_TIMEOUT" >> "$EGRESS_FILE" 2>/dev/null &
MQTT_SUB_PID=$!
echo "$MQTT_SUB_PID" >> "${SYSTEST_TMP}/mqtt_sub_pids.txt"
# Wait until the device has received SUBACK (ingress subscribed) so no publishes are lost.
log_info "Waiting for device ingress subscription..."
if ! wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"; then
    systest_fail "$TEST_ID" "Device did not report ingress subscribed in time"
fi

# Publish 5 messages with 1s gap so the device receives and processes all of them.
for i in 1 2 3 4 5; do
    mqtt_publish "$INGRESS" "{\"seq\":$i}"
    sleep 1
done

# Wait for subscriber to finish (either 3 messages or MQTT_RESULT_TIMEOUT).
wait "$MQTT_SUB_PID" 2>/dev/null || true
MQTT_SUB_PID=""

received=$(wc -l < "$EGRESS_FILE" | tr -d ' ')
log_info "Egress messages received: $received (expected 3)"

[ "$received" -eq 3 ] \
    || systest_fail "$TEST_ID" "Expected 3 egress messages, got $received"

# Allow the firmware's DLQ monitor task (logs every 1 s) to run after
# processing.  Scale the settle delay with the result timeout to account for
# variable device responsiveness.
dlq_settle=$(( MQTT_RESULT_TIMEOUT / 8 ))
[ "$dlq_settle" -lt 4 ] && dlq_settle=4
sleep "$dlq_settle"

assert_dlq_count 2 "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Expected DLQ count=2 for rate-limited messages"

systest_pass "$TEST_ID"
