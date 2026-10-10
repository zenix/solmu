#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST001 — mqtt_sub → (no stages) → mqtt_pub
# Verifies that a message published to the ingress topic arrives unchanged at
# the egress topic.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST001"
INGRESS="gw/st001/in"
EGRESS="gw/st001/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST001_passthrough.json"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"value":42}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message received on $EGRESS within ${MQTT_RESULT_TIMEOUT}s"

echo "$payload" | grep -q "42" \
    || systest_fail "$TEST_ID" "Expected value 42 in egress payload, got: $payload"

systest_pass "$TEST_ID"
