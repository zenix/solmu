#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST008 — mqtt_sub(device_auth=true) → device_filter(whitelist=[dev_allowed]) → mqtt_pub
# Two registered devices; only the whitelisted one reaches egress.
#   gw/st008/dev/dev_allowed  → passes device_filter
#   gw/st008/dev/dev_other    → blocked by device_filter (DLQ count = 1)
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST008"
EGRESS="gw/st008/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST008_device_filter.json"

# --- Allowed device: must reach egress ---
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "gw/st008/dev/dev_allowed" '{"temp":22}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "Message from dev_allowed not received at egress"
echo "$payload" | grep -q "22" \
    || systest_fail "$TEST_ID" "Payload mismatch for allowed device: $payload"

# --- Non-whitelisted registered device: must be blocked ---
recv_file2=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_NEGATIVE_TIMEOUT")
mqtt_publish "gw/st008/dev/dev_other" '{"temp":25}'

if blocked_payload=$(mqtt_wait_result "$recv_file2" "$MQTT_NEGATIVE_TIMEOUT"); then
    systest_fail "$TEST_ID" "dev_other should be blocked by device_filter (got: $blocked_payload)"
fi

assert_dlq_count 1 "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Expected DLQ count=1 for device_filter rejection"

systest_pass "$TEST_ID"
