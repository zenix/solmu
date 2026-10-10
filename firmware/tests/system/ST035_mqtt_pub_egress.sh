#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST035 — mqtt_sub → mqtt_pub egress (standalone egress validation)
#
# Publishes {"value":35} on the ingress topic and verifies it arrives on
# the egress topic via mqtt_pub.  Validates the mqtt_pub module as a
# dedicated egress test.
#
# Works in --flash mode.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST035"
INGRESS="gw/st035/in"
EGRESS="gw/st035/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST035_mqtt_pub_egress.json"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

mqtt_publish "$INGRESS" '{"value":35}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message received on $EGRESS within ${MQTT_RESULT_TIMEOUT}s"

echo "$payload" | grep -q "35" \
    || systest_fail "$TEST_ID" "Expected value 35 in egress payload, got: $payload"

systest_pass "$TEST_ID"
