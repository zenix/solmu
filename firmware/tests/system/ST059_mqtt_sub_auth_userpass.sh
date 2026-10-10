#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST059 — MQTT Subscribe with userpass catch-all device attribution
#
# Verifies that a "userpass" auth entry in the mqtt_sub auth map acts as
# catch-all device attribution: all messages on the subscription are
# attributed to the userpass entry's device_id. The broker is anonymous
# (no credentials) — username/password fields are not used for broker
# CONNECT. Only device_id matters.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST059"
INGRESS="gw/st059/in"
EGRESS="gw/st059/out"

teardown() { systest_teardown; }
trap teardown EXIT

# Anonymous broker — no credentials needed
start_mqtt_broker

ensure_idf
nvs_bin=$(gen_nvs_image "${SYSTEST_CONFIGS}/ST059_mqtt_sub_auth_userpass.json")
start_firmware "$nvs_bin"
wait_firmware_ready

# Subscribe to egress topic (anonymous)
recv_file="${SYSTEST_TMP}/mqtt_recv_st059.txt"
: > "$recv_file"
mosquitto_sub -h "$MQTT_HOST" -p "$MQTT_PORT" \
    -t "$EGRESS" -C 1 -W "$MQTT_RESULT_TIMEOUT" > "$recv_file" 2>/dev/null &
MQTT_SUB_PID=$!
echo "$MQTT_SUB_PID" >> "${SYSTEST_TMP}/mqtt_sub_pids.txt"
sleep 3

# Publish to ingress topic (anonymous)
mosquitto_pub -h "$MQTT_HOST" -p "$MQTT_PORT" \
    -t "$INGRESS" -m '{"value":59}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message received on $EGRESS within ${MQTT_RESULT_TIMEOUT}s"

echo "$payload" | grep -q "59" \
    || systest_fail "$TEST_ID" "Expected value 59 in egress payload, got: $payload"

# Verify device attribution: egress message should contain device_id "broker1"
# (set by catch-all userpass entry in auth store)
echo "$payload" | grep -q "broker1" \
    || systest_fail "$TEST_ID" "Expected device_id 'broker1' in egress payload (catch-all attribution), got: $payload"

systest_pass "$TEST_ID"
