#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST006 — mqtt_sub(gw/st006/src/+) → topic_match(pattern=gw/st006/src/pass) → mqtt_pub
# Publishes to two sub-topics: one matching the pattern (passes) and one not
# matching (blocked, DLQ count = 1).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST006"
EGRESS="gw/st006/result"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST006_topic_match.json"

# --- Matching topic: must pass ---
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "gw/st006/src/pass" '{"value":1}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "Matching topic message not received at egress"
echo "$payload" | grep -q "1" \
    || systest_fail "$TEST_ID" "Matching payload mismatch: $payload"

# --- Non-matching topic: must be blocked ---
recv_file2=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_NEGATIVE_TIMEOUT")
mqtt_publish "gw/st006/src/skip" '{"value":2}'

if bad_payload=$(mqtt_wait_result "$recv_file2" "$MQTT_NEGATIVE_TIMEOUT"); then
    systest_fail "$TEST_ID" "Non-matching topic message should not reach egress (got: $bad_payload)"
fi

assert_dlq_count 1 "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Expected DLQ count=1 for topic-rejected message"

systest_pass "$TEST_ID"
