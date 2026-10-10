#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST028 — http_listen(device_auth=true): no auth headers / X-Device-Id only
#
# Case 1: no auth headers at all → HTTP 403, DLQ count=1
# Case 2: X-Device-Id only (no credential) → HTTP 403, DLQ count=2
#   This verifies that the legacy backward-compat path was removed —
#   even registered devices get 403 without a credential header.
#
# Works in --flash mode.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST028"
EGRESS="gw/st028/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST028_http_auth_noheaders.json"

log_info "Waiting for device IP in serial log..."
if ! wait_serial "ip:" 30 2>/dev/null; then
    log_warn "Device IP not found in serial log"
fi
DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

wait_for_device_port "$DEVICE_IP" 8085 \
    || systest_fail "$TEST_ID" "Device http_listen port 8085 not reachable"

# ── Case 1: no auth headers at all → 403 ─────────────────────────────────────
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_NEGATIVE_TIMEOUT")

log_info "Case 1: POSTing with no auth headers (expect 403)..."
http_code=$(curl -s -o /dev/null -w '%{http_code}' \
    -X POST "http://${DEVICE_IP}:8085/data" \
    -H "Content-Type: application/json" \
    -d '{"value":28}' \
    --max-time 15) \
    || systest_fail "$TEST_ID" "curl failed (case 1)"

[ "$http_code" = "403" ] \
    || systest_fail "$TEST_ID" "Case 1: expected HTTP 403, got $http_code"

if payload=$(mqtt_wait_result "$recv_file" "$MQTT_NEGATIVE_TIMEOUT"); then
    systest_fail "$TEST_ID" "Case 1: no-header POST should not reach egress (got: $payload)"
fi

assert_dlq_count 1 "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Case 1: expected DLQ count=1"

log_info "Case 1 passed (403 + DLQ=1)."

# ── Case 2: X-Device-Id only (no credential) → 403 ───────────────────────────
recv_file2=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_NEGATIVE_TIMEOUT")

log_info "Case 2: POSTing with X-Device-Id only, no credential (expect 403)..."
http_code2=$(curl -s -o /dev/null -w '%{http_code}' \
    -X POST "http://${DEVICE_IP}:8085/data" \
    -H "Content-Type: application/json" \
    -H "X-Device-Id: sensor_e" \
    -d '{"value":28}' \
    --max-time 15) \
    || systest_fail "$TEST_ID" "curl failed (case 2)"

[ "$http_code2" = "403" ] \
    || systest_fail "$TEST_ID" "Case 2: expected HTTP 403 for X-Device-Id without credential, got $http_code2"

if payload2=$(mqtt_wait_result "$recv_file2" "$MQTT_NEGATIVE_TIMEOUT"); then
    systest_fail "$TEST_ID" "Case 2: X-Device-Id-only POST should not reach egress (got: $payload2)"
fi

assert_dlq_count 2 "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Case 2: expected DLQ count=2"

log_info "Case 2 passed (403 + DLQ=2)."

systest_pass "$TEST_ID"
