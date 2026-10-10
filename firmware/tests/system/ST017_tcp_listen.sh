#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST017 — tcp_listen(port=9000) → mqtt_pub
#
# The device opens a TCP server socket on port 9000. The host connects and
# sends a JSON line; the message is forwarded to the MQTT egress topic.
#
# Requires host→device network reachability (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST017"
EGRESS="gw/st017/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST017_tcp_listen.json"

DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

wait_for_device_port "$DEVICE_IP" 9000 \
    || systest_fail "$TEST_ID" "Device tcp_listen port 9000 not reachable — check SLIP bridge and firmware boot"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

log_info "Connecting to TCP ${DEVICE_IP}:9000 and sending payload..."
# Use `timeout` to cap the nc connect + send to 15 s.  Without this, nc blocks
# at connect() indefinitely when a SYN-ACK is delayed, causing the test to
# hang for up to ~127 s (kernel TCP-SYN timeout).
echo '{"value":77}' | timeout 15 nc -q 1 "$DEVICE_IP" 9000 \
    || systest_fail "$TEST_ID" "TCP connect/send to device failed (nc)"

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No MQTT egress message after TCP send to device"

echo "$payload" | grep -q "77" \
    || systest_fail "$TEST_ID" "Expected value 77 in egress payload: $payload"

systest_pass "$TEST_ID"
