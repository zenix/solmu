#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST024 — http_listen(device_auth=true) Bearer token: valid credential → 200
#
# Sends a POST with a correct Bearer token + X-Device-Id header.
# Device uses auth method "token".  Expects HTTP 200 and the message to
# reach the MQTT egress topic.
#
# Works in --flash mode.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST024"
EGRESS="gw/st024/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST024_http_auth_bearer.json"

log_info "Waiting for device IP in serial log..."
if ! wait_serial "ip:" 30 2>/dev/null; then
    log_warn "Device IP not found in serial log; using DEVICE_IP env var or 192.168.1.100"
fi
DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

wait_for_device_port "$DEVICE_IP" 8081 \
    || systest_fail "$TEST_ID" "Device http_listen port 8081 not reachable"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

log_info "POSTing with valid Bearer token..."
http_code=$(curl -s -o /dev/null -w '%{http_code}' \
    -X POST "http://${DEVICE_IP}:8081/data" \
    -H "Content-Type: application/json" \
    -H "Authorization: Bearer secret_token_a" \
    -H "X-Device-Id: sensor_a" \
    -d '{"value":24}' \
    --max-time 15) \
    || systest_fail "$TEST_ID" "curl failed"

[ "$http_code" = "200" ] \
    || systest_fail "$TEST_ID" "Expected HTTP 200, got $http_code"

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No MQTT egress message after authenticated POST"

echo "$payload" | grep -q "24" \
    || systest_fail "$TEST_ID" "Expected value 24 in egress payload: $payload"

systest_pass "$TEST_ID"
