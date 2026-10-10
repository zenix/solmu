#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST003 — mqtt_sub → range_check(0–100) → mqtt_pub  [out-of-range value blocked]
# Publishes a value outside the configured range, expects no egress message and
# exactly one DLQ entry (reason: FILTERED).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST003"
INGRESS="gw/st002/in"   # reuses ST002 config (same pipeline id "st002")
EGRESS="gw/st002/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST002_range_filter.json"

# Subscribe first, wait for device ingress, then publish so we can confirm no message arrives.
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_NEGATIVE_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"value":150}'

# Wait the full negative window; no message should arrive.
# Use `if` to avoid triggering set -e when mqtt_wait_result exits non-zero.
if egress_payload=$(mqtt_wait_result "$recv_file" "$MQTT_NEGATIVE_TIMEOUT"); then
    systest_fail "$TEST_ID" "Out-of-range message should not reach egress (got: $egress_payload)"
fi

# Confirm the filtered message landed in the DLQ.
assert_dlq_count 1 "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Expected DLQ count=1 after blocked message"

systest_pass "$TEST_ID"
