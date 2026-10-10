#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST051 — MQTT username/password authentication
#
# mqtt_sub (ingress) + mqtt_pub (egress), both with username/password.
# Verifies that the device connects to a password-protected Mosquitto broker
# and correctly passes messages through.
#
# Uses start_mqtt_broker_with_auth instead of the anonymous broker.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST051"
INGRESS="gw/st051/in"
EGRESS="gw/st051/out"
MQTT_USER="gwuser"
MQTT_PASS="gwpass123"

teardown() { systest_teardown; }
trap teardown EXIT

start_mqtt_broker_with_auth "$MQTT_USER" "$MQTT_PASS"

ensure_idf
nvs_bin=$(gen_nvs_image "${SYSTEST_CONFIGS}/ST051_mqtt_userpass.json")
start_firmware "$nvs_bin"
wait_firmware_ready

# Subscribe to egress topic with auth credentials
recv_file="${SYSTEST_TMP}/mqtt_recv_st051.txt"
: > "$recv_file"
mosquitto_sub -h "$MQTT_HOST" -p "$MQTT_PORT" \
    -u "$MQTT_USER" -P "$MQTT_PASS" \
    -t "$EGRESS" -C 1 -W "$MQTT_RESULT_TIMEOUT" > "$recv_file" 2>/dev/null &
MQTT_SUB_PID=$!
echo "$MQTT_SUB_PID" >> "${SYSTEST_TMP}/mqtt_sub_pids.txt"
sleep 3

# Publish to ingress topic with auth credentials
mosquitto_pub -h "$MQTT_HOST" -p "$MQTT_PORT" \
    -u "$MQTT_USER" -P "$MQTT_PASS" \
    -t "$INGRESS" -m '{"value":51}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message received on $EGRESS within ${MQTT_RESULT_TIMEOUT}s"

echo "$payload" | grep -q "51" \
    || systest_fail "$TEST_ID" "Expected value 51 in egress payload, got: $payload"

systest_pass "$TEST_ID"
