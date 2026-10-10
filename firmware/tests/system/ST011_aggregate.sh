#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST011 — mqtt_sub → aggregate(field=value, window_count=3) → mqtt_pub
# Sends 3 messages. The first two are accumulated (DLQ count = 2); the third
# triggers emission of a JSON object containing avg, min, max, count=3.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST011"
INGRESS="gw/st011/in"
EGRESS="gw/st011/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST011_aggregate.json"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"

mqtt_publish "$INGRESS" '{"value":10}'
sleep 0.3
mqtt_publish "$INGRESS" '{"value":20}'
sleep 0.3
mqtt_publish "$INGRESS" '{"value":30}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No aggregate output received at egress after 3 messages"

echo "$payload" | grep -q "avg" \
    || systest_fail "$TEST_ID" "'avg' field missing in aggregate output: $payload"

echo "$payload" | grep -q '"count"' \
    || systest_fail "$TEST_ID" "'count' field missing in aggregate output: $payload"

# avg of 10, 20, 30 = 20
echo "$payload" | grep -qE '"avg"\s*:\s*20' \
    || systest_fail "$TEST_ID" "Expected avg=20 in aggregate output: $payload"

# First two messages were suppressed → 2 DLQ entries
assert_dlq_count 2 "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Expected DLQ count=2 for accumulated messages"

systest_pass "$TEST_ID"
