#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST060 — http_listen(device_auth=true) Basic auth: userpass method → 200
#
# Sends a POST with Authorization: Basic base64(sensor_up:up_secret_60).
# Device uses auth method "userpass" — exercises the password validation
# path in ingress_auth_authenticate().
#
# Works in --flash mode.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST060"
EGRESS="gw/st060/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST060_http_auth_userpass.json"

log_info "Waiting for device IP in serial log..."
if ! wait_serial "ip:" 30 2>/dev/null; then
    log_warn "Device IP not found in serial log"
fi
DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

wait_for_device_port "$DEVICE_IP" 8086 \
    || systest_fail "$TEST_ID" "Device http_listen port 8086 not reachable"

# Basic auth: base64("sensor_up:up_secret_60")
BASIC_CRED=$(printf 'sensor_up:up_secret_60' | base64 | tr -d '\n')

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

log_info "POSTing with valid userpass Basic auth credential..."
http_code=$(curl -s -o /dev/null -w '%{http_code}' \
    -X POST "http://${DEVICE_IP}:8086/data" \
    -H "Content-Type: application/json" \
    -H "Authorization: Basic ${BASIC_CRED}" \
    -d '{"value":60}' \
    --max-time 15) \
    || systest_fail "$TEST_ID" "curl failed"

[ "$http_code" = "200" ] \
    || systest_fail "$TEST_ID" "Expected HTTP 200, got $http_code"

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No MQTT egress message after userpass Basic-auth POST"

echo "$payload" | grep -q "60" \
    || systest_fail "$TEST_ID" "Expected value 60 in egress payload: $payload"

systest_pass "$TEST_ID"
