#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST061 — http_listen(device_auth=true) userpass auth rejection
#
# Case 1: wrong password → HTTP 401, DLQ count=1, no egress
# Case 2: unknown device → HTTP 403, DLQ count=2, no egress
#
# Device uses auth method "userpass" — exercises the password validation
# rejection path in ingress_auth_authenticate().
#
# Works in --flash mode.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST061"
EGRESS="gw/st061/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST061_http_auth_userpass_reject.json"

log_info "Waiting for device IP in serial log..."
if ! wait_serial "ip:" 30 2>/dev/null; then
    log_warn "Device IP not found in serial log"
fi
DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

wait_for_device_port "$DEVICE_IP" 8087 \
    || systest_fail "$TEST_ID" "Device http_listen port 8087 not reachable"

# ── Case 1: wrong password → 401 ─────────────────────────────────────────────
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_NEGATIVE_TIMEOUT")

# Basic auth: base64("sensor_up:wrong_password")
BAD_CRED=$(printf 'sensor_up:wrong_password' | base64 | tr -d '\n')

log_info "Case 1: POSTing with WRONG password (expect 401)..."
http_code=$(curl -s -o /dev/null -w '%{http_code}' \
    -X POST "http://${DEVICE_IP}:8087/data" \
    -H "Content-Type: application/json" \
    -H "Authorization: Basic ${BAD_CRED}" \
    -d '{"value":61}' \
    --max-time 15) \
    || systest_fail "$TEST_ID" "curl failed (case 1)"

[ "$http_code" = "401" ] \
    || systest_fail "$TEST_ID" "Case 1: expected HTTP 401, got $http_code"

if payload=$(mqtt_wait_result "$recv_file" "$MQTT_NEGATIVE_TIMEOUT"); then
    systest_fail "$TEST_ID" "Case 1: message should NOT reach egress (got: $payload)"
fi

assert_dlq_count 1 "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Case 1: expected DLQ count=1"

log_info "Case 1 passed (401 + DLQ=1)."

# ── Case 2: unknown device → 403 ─────────────────────────────────────────────
recv_file2=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_NEGATIVE_TIMEOUT")

# Basic auth: base64("ghost_device:any_pass")
GHOST_CRED=$(printf 'ghost_device:any_pass' | base64 | tr -d '\n')

log_info "Case 2: POSTing with unknown device ID (expect 403)..."
http_code2=$(curl -s -o /dev/null -w '%{http_code}' \
    -X POST "http://${DEVICE_IP}:8087/data" \
    -H "Content-Type: application/json" \
    -H "Authorization: Basic ${GHOST_CRED}" \
    -d '{"value":61}' \
    --max-time 15) \
    || systest_fail "$TEST_ID" "curl failed (case 2)"

[ "$http_code2" = "403" ] \
    || systest_fail "$TEST_ID" "Case 2: expected HTTP 403, got $http_code2"

if payload2=$(mqtt_wait_result "$recv_file2" "$MQTT_NEGATIVE_TIMEOUT"); then
    systest_fail "$TEST_ID" "Case 2: message should NOT reach egress (got: $payload2)"
fi

assert_dlq_count 2 "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Case 2: expected DLQ count=2"

log_info "Case 2 passed (403 + DLQ=2)."

systest_pass "$TEST_ID"
