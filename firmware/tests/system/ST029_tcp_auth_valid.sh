#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST029 — tcp_listen(device_auth=true): valid JSON auth frame + data → egress
#
# Sends the JSON auth frame {"id":"...","token":"..."} as the first message
# on a single TCP connection, followed by the data payload.  Device uses
# auth method "psk" — exercises ATECC HMAC path when hardware is present.
#
# Auth frame and data MUST be sent on the same TCP connection (tcp_listen
# consumes the first recv as the auth buffer, subsequent recvs as data).
#
# Works in --flash mode.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST029"
EGRESS="gw/st029/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST029_tcp_auth_valid.json"

DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

wait_for_device_port "$DEVICE_IP" 9001 \
    || systest_fail "$TEST_ID" "Device tcp_listen port 9001 not reachable"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

log_info "Connecting to TCP ${DEVICE_IP}:9001, sending auth frame then data..."
# Send auth frame, wait 1 s for processing, then send data, then close.
{
    printf '{"id":"tcp_device","token":"tcp_secret_psk"}'
    sleep 1
    printf '{"value":29}'
    sleep 1
} | timeout 20 nc -q 2 "$DEVICE_IP" 9001 \
    || log_warn "nc exited non-zero (may be normal after remote close)"

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No MQTT egress message after authenticated TCP session"

echo "$payload" | grep -q "29" \
    || systest_fail "$TEST_ID" "Expected value 29 in egress payload: $payload"

systest_pass "$TEST_ID"
