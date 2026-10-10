#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST014 — mqtt_sub → range_check(0–200) → unit_convert(value, ×0.5) → json_map(half→reading) → mqtt_pub
# Input:  {"value":100}
# Pipeline:
#   range_check: 100 ∈ [0,200] → pass
#   unit_convert: half = 0.5 × 100 + 0 = 50
#   json_map: rename half → reading
# Output: {"value":100,"reading":50}  (original field kept; half renamed)
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST014"
INGRESS="gw/st014/in"
EGRESS="gw/st014/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST014_multi_stage.json"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"value":100}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message received at egress after multi-stage pipeline"

echo "$payload" | grep -q "reading" \
    || systest_fail "$TEST_ID" "Field 'reading' missing after json_map: $payload"

echo "$payload" | grep -qE '"reading"\s*:\s*50' \
    || systest_fail "$TEST_ID" "Expected reading=50 after unit_convert+json_map: $payload"

# Out-of-range value must still be blocked by range_check
recv_file2=$(mqtt_subscribe_bg "$EGRESS" 6)
mqtt_publish "$INGRESS" '{"value":300}'

if blocked=$(mqtt_wait_result "$recv_file2" 6); then
    systest_fail "$TEST_ID" "Out-of-range value 300 should be blocked by range_check (got: $blocked)"
fi

systest_pass "$TEST_ID"
