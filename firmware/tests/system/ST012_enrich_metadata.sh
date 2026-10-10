#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST012 — mqtt_sub → enrich_metadata(timestamp=true, topic=true) → mqtt_pub
# Input:  {"value":1}
# Output: {"value":1,"timestamp_ms":<n>,"topic":"gw/st012/in"}
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST012"
INGRESS="gw/st012/in"
EGRESS="gw/st012/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST012_enrich_metadata.json"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"value":1}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message received at egress after enrich_metadata"

echo "$payload" | grep -q "timestamp_ms" \
    || systest_fail "$TEST_ID" "'timestamp_ms' not injected: $payload"

echo "$payload" | grep -q "topic" \
    || systest_fail "$TEST_ID" "'topic' field not injected: $payload"

echo "$payload" | grep -q "gw/st012/in" \
    || systest_fail "$TEST_ID" "Injected topic value incorrect: $payload"

systest_pass "$TEST_ID"
