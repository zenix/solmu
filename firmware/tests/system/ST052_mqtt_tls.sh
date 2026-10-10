#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST052 — MQTT TLS with custom CA cert
#
# mqtt_sub (ingress) + mqtt_pub (egress), both with ca_cert_pem over mqtts://.
# Verifies that the device validates the broker's TLS certificate using the
# provided CA.  Both ingress and egress connect to the TLS broker.
#
# Uses start_mqtt_broker_with_tls (server-side TLS only, no client cert).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST052"
INGRESS="gw/st052/in"
EGRESS="gw/st052/out"

teardown() { systest_teardown; }
trap teardown EXIT

start_mqtt_broker_with_tls "false"

ensure_idf
nvs_bin=$(gen_nvs_image "${SYSTEST_CONFIGS}/ST052_mqtt_tls.json")
start_firmware "$nvs_bin"
wait_firmware_ready

certs_dir="${SYSTEST_TMP}/certs"

# Subscribe to egress topic over TLS
recv_file="${SYSTEST_TMP}/mqtt_recv_st052.txt"
: > "$recv_file"
mosquitto_sub -h "$MQTT_HOST" -p "$MQTTS_PORT" \
    --cafile "${certs_dir}/mock_ca.crt" \
    -t "$EGRESS" -C 1 -W "$MQTT_RESULT_TIMEOUT" > "$recv_file" 2>/dev/null &
MQTT_SUB_PID=$!
echo "$MQTT_SUB_PID" >> "${SYSTEST_TMP}/mqtt_sub_pids.txt"
sleep 3

# Publish to ingress topic over TLS
mosquitto_pub -h "$MQTT_HOST" -p "$MQTTS_PORT" \
    --cafile "${certs_dir}/mock_ca.crt" \
    -t "$INGRESS" -m '{"value":52}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message received on $EGRESS within ${MQTT_RESULT_TIMEOUT}s"

echo "$payload" | grep -q "52" \
    || systest_fail "$TEST_ID" "Expected value 52 in egress payload, got: $payload"

systest_pass "$TEST_ID"
