#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST004 — mqtt_sub → deduplicate(window_ms=5000) → mqtt_pub
# Sends the same payload twice within the dedup window; only the first message
# must reach egress. The second is suppressed (DLQ count = 1).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST004"
INGRESS="gw/st004/in"
EGRESS="gw/st004/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST004_deduplicate.json"

# --- First message: must pass ---
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"value":7}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "First (unique) message not received at egress"
echo "$payload" | grep -q "7" \
    || systest_fail "$TEST_ID" "First message payload mismatch: $payload"

# --- Second identical message: must be deduplicated ---
recv_file2=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_NEGATIVE_TIMEOUT")
mqtt_publish "$INGRESS" '{"value":7}'

if dup_payload=$(mqtt_wait_result "$recv_file2" "$MQTT_NEGATIVE_TIMEOUT"); then
    systest_fail "$TEST_ID" "Duplicate message should not reach egress (got: $dup_payload)"
fi

assert_dlq_count 1 "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Expected DLQ count=1 for deduplicated message"

systest_pass "$TEST_ID"
