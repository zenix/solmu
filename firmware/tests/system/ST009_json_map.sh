#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST009 — mqtt_sub → json_map(value→reading, drop raw) → mqtt_pub
# Input:  {"value":55,"raw":999}
# Output: {"reading":55}  (value renamed to reading, raw field dropped)
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST009"
INGRESS="gw/st009/in"
EGRESS="gw/st009/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST009_json_map.json"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"value":55,"raw":999}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message received at egress after json_map"

echo "$payload" | grep -q "reading" \
    || systest_fail "$TEST_ID" "Field 'reading' not found in output: $payload"

echo "$payload" | grep -q "55" \
    || systest_fail "$TEST_ID" "Value 55 not found under 'reading': $payload"

echo "$payload" | grep -vq "raw" \
    || systest_fail "$TEST_ID" "Field 'raw' should have been dropped: $payload"

systest_pass "$TEST_ID"
