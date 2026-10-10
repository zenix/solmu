#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST025 — http_listen(device_auth=true) Basic auth: valid credential → 200
#
# Sends a POST with Authorization: Basic base64(sensor_b:secret_psk_b).
# Device uses auth method "psk" — exercises ATECC608C HMAC-SHA256 path
# when hardware is present, software constant-time compare otherwise.
#
# Works in --flash mode.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST025"
EGRESS="gw/st025/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST025_http_auth_basic.json"

log_info "Waiting for device IP in serial log..."
if ! wait_serial "ip:" 30 2>/dev/null; then
    log_warn "Device IP not found in serial log"
fi
DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

wait_for_device_port "$DEVICE_IP" 8082 \
    || systest_fail "$TEST_ID" "Device http_listen port 8082 not reachable"

# Basic auth: base64("sensor_b:secret_psk_b")
BASIC_CRED=$(printf 'sensor_b:secret_psk_b' | base64 | tr -d '\n')

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

log_info "POSTing with valid Basic auth credential..."
http_code=$(curl -s -o /dev/null -w '%{http_code}' \
    -X POST "http://${DEVICE_IP}:8082/data" \
    -H "Content-Type: application/json" \
    -H "Authorization: Basic ${BASIC_CRED}" \
    -d '{"value":25}' \
    --max-time 15) \
    || systest_fail "$TEST_ID" "curl failed"

[ "$http_code" = "200" ] \
    || systest_fail "$TEST_ID" "Expected HTTP 200, got $http_code"

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No MQTT egress message after Basic-auth POST"

echo "$payload" | grep -q "25" \
    || systest_fail "$TEST_ID" "Expected value 25 in egress payload: $payload"

systest_pass "$TEST_ID"
