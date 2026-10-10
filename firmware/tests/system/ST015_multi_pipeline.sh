#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST015 — two concurrent pipelines receiving and forwarding independently
#
# Pipeline 1: mqtt_sub(pipe1/in) → (no stages) → mqtt_pub(pipe1/out)
# Pipeline 2: mqtt_sub(pipe2/in) → range_check(0–100)  → mqtt_pub(pipe2/out)
#
# Both pipelines must receive messages simultaneously without interference.
# A filtered message on pipe2 must not affect pipe1.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST015"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST015_multi_pipeline.json"

# Subscribe to both egress topics before publishing
recv_p1=$(mqtt_subscribe_bg "gw/st015/pipe1/out" "$MQTT_RESULT_TIMEOUT")
recv_p2=$(mqtt_subscribe_bg "gw/st015/pipe2/out" "$MQTT_RESULT_TIMEOUT")
MQTT_P2_PID=$MQTT_SUB_PID   # save p2 subscriber PID

wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "gw/st015/pipe1/in" '{"pipe":1,"value":10}'
mqtt_publish "gw/st015/pipe2/in" '{"pipe":2,"value":50}'

# Collect pipe1 result (no filter)
payload1=$(mqtt_wait_result "$recv_p1" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "Pipeline 1 egress did not receive message"
echo "$payload1" | grep -q '"pipe"' \
    || systest_fail "$TEST_ID" "Pipeline 1 egress payload malformed: $payload1"

# Collect pipe2 result (range_check passes for value=50)
MQTT_SUB_PID=$MQTT_P2_PID
payload2=$(mqtt_wait_result "$recv_p2" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "Pipeline 2 egress did not receive in-range message"
echo "$payload2" | grep -q "50" \
    || systest_fail "$TEST_ID" "Pipeline 2 egress payload mismatch: $payload2"

# Verify pipeline 2 filter works: out-of-range on pipe2 must not reach egress
recv_p2b=$(mqtt_subscribe_bg "gw/st015/pipe2/out" 6)
mqtt_publish "gw/st015/pipe2/in" '{"pipe":2,"value":200}'

if oob=$(mqtt_wait_result "$recv_p2b" 6); then
    systest_fail "$TEST_ID" "Out-of-range value on pipe2 should be blocked (got: $oob)"
fi

systest_pass "$TEST_ID"
