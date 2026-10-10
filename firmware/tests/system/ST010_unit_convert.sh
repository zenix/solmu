#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST010 — mqtt_sub → unit_convert(celsius → fahrenheit: y = 1.8x + 32) → mqtt_pub
# Input:  {"celsius":0}
# Output: {"celsius":0,"fahrenheit":32.0}
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST010"
INGRESS="gw/st010/in"
EGRESS="gw/st010/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST010_unit_convert.json"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"celsius":0}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message received at egress after unit_convert"

echo "$payload" | grep -q "fahrenheit" \
    || systest_fail "$TEST_ID" "Field 'fahrenheit' not found in output: $payload"

# 0°C = 32°F — look for "32" in the payload (as int or float)
echo "$payload" | grep -qE '"fahrenheit"\s*:\s*32' \
    || systest_fail "$TEST_ID" "Expected fahrenheit=32 in output: $payload"

systest_pass "$TEST_ID"
