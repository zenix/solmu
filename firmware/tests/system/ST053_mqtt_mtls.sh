#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST053 — MQTT mTLS (mutual TLS)
#
# mqtt_sub (ingress) + mqtt_pub (egress), both with ca_cert_pem,
# client_cert_pem, and client_key_pem over mqtts://.
# Verifies full mutual TLS — Mosquitto requires a valid client certificate
# and the device presents one signed by the mock CA.
#
# Uses start_mqtt_broker_with_tls "true" (require_certificate).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST053"
INGRESS="gw/st053/in"
EGRESS="gw/st053/out"

teardown() { systest_teardown; }
trap teardown EXIT

start_mqtt_broker_with_tls "true"

ensure_idf
nvs_bin=$(gen_nvs_image "${SYSTEST_CONFIGS}/ST053_mqtt_mtls.json")
start_firmware "$nvs_bin"
wait_firmware_ready

certs_dir="${SYSTEST_TMP}/certs"

# Subscribe to egress topic over mTLS (host also presents client cert)
recv_file="${SYSTEST_TMP}/mqtt_recv_st053.txt"
: > "$recv_file"
mosquitto_sub -h "$MQTT_HOST" -p "$MQTTS_PORT" \
    --cafile "${certs_dir}/mock_ca.crt" \
    --cert "${certs_dir}/mock_device.crt" \
    --key "${certs_dir}/mock_device.key" \
    -t "$EGRESS" -C 1 -W "$MQTT_RESULT_TIMEOUT" > "$recv_file" 2>/dev/null &
MQTT_SUB_PID=$!
echo "$MQTT_SUB_PID" >> "${SYSTEST_TMP}/mqtt_sub_pids.txt"
sleep 3

# Publish to ingress topic over mTLS
mosquitto_pub -h "$MQTT_HOST" -p "$MQTTS_PORT" \
    --cafile "${certs_dir}/mock_ca.crt" \
    --cert "${certs_dir}/mock_device.crt" \
    --key "${certs_dir}/mock_device.key" \
    -t "$INGRESS" -m '{"value":53}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message received on $EGRESS within ${MQTT_RESULT_TIMEOUT}s"

echo "$payload" | grep -q "53" \
    || systest_fail "$TEST_ID" "Expected value 53 in egress payload, got: $payload"

systest_pass "$TEST_ID"
