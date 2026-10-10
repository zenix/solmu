#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST002 — mqtt_sub → range_check(0–100) → mqtt_pub  [in-range value passes]
# Publishes a value within the configured range and expects it at egress.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST002"
INGRESS="gw/st002/in"
EGRESS="gw/st002/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST002_range_filter.json"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"value":42}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "In-range message (value=42) not received at egress"

echo "$payload" | grep -q "42" \
    || systest_fail "$TEST_ID" "Expected value 42 in egress payload, got: $payload"

systest_pass "$TEST_ID"
