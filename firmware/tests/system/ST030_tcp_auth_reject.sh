#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST030 — tcp_listen(device_auth=true): invalid auth frame → connection closed
#
# Sends a JSON auth frame with the wrong token.  The firmware silently
# closes the connection.  No message must reach egress.
#
# TCP auth failures do NOT push to DLQ (the auth frame itself is not a
# data message envelope — the connection is closed before any message_envelope_t
# is allocated).  The serial log sentinel "TCP auth failed" confirms rejection.
#
# Works in --flash mode.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST030"
EGRESS="gw/st030/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST030_tcp_auth_reject.json"

DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

wait_for_device_port "$DEVICE_IP" 9002 \
    || systest_fail "$TEST_ID" "Device tcp_listen port 9002 not reachable"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_NEGATIVE_TIMEOUT")

log_info "Sending bad auth frame to TCP ${DEVICE_IP}:9002..."
{
    printf '{"id":"tcp_device2","token":"wrong_token"}'
    sleep 2
} | timeout 10 nc -q 1 "$DEVICE_IP" 9002 || true  # non-zero exit is expected

# No egress message must have been forwarded
if payload=$(mqtt_wait_result "$recv_file" "$MQTT_NEGATIVE_TIMEOUT"); then
    systest_fail "$TEST_ID" "Message should NOT reach egress after bad TCP auth frame (got: $payload)"
fi

# Verify the firmware logged the auth failure
wait_serial "TCP auth failed" "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Expected 'TCP auth failed' in serial log"

systest_pass "$TEST_ID"
