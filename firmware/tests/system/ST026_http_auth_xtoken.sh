#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST026 — http_listen(device_auth=true) X-Device-Id + X-Device-Token: valid → 200
#
# Sends a POST with X-Device-Id and X-Device-Token custom headers.
# Device uses auth method "token".
#
# Works in --flash mode.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST026"
EGRESS="gw/st026/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST026_http_auth_xtoken.json"

log_info "Waiting for device IP in serial log..."
if ! wait_serial "ip:" 30 2>/dev/null; then
    log_warn "Device IP not found in serial log"
fi
DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

wait_for_device_port "$DEVICE_IP" 8083 \
    || systest_fail "$TEST_ID" "Device http_listen port 8083 not reachable"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

log_info "POSTing with X-Device-Id + X-Device-Token headers..."
http_code=$(curl -s -o /dev/null -w '%{http_code}' \
    -X POST "http://${DEVICE_IP}:8083/data" \
    -H "Content-Type: application/json" \
    -H "X-Device-Id: sensor_c" \
    -H "X-Device-Token: xtoken_secret_c" \
    -d '{"value":26}' \
    --max-time 15) \
    || systest_fail "$TEST_ID" "curl failed"

[ "$http_code" = "200" ] \
    || systest_fail "$TEST_ID" "Expected HTTP 200, got $http_code"

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No MQTT egress message after X-Device-Token POST"

echo "$payload" | grep -q "26" \
    || systest_fail "$TEST_ID" "Expected value 26 in egress payload: $payload"

systest_pass "$TEST_ID"
