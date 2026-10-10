#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST016 — http_listen(port=8080, path=/data) → mqtt_pub
#
# The device runs an HTTP server. The host POSTs JSON to it; the message is
# forwarded to the MQTT egress topic.
#
# Requires host→device network reachability (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST016"
EGRESS="gw/st016/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST016_http_listen.json"

# Determine device IP from serial log (provisioning logs the assigned IP).
log_info "Waiting for device IP in serial log..."
if ! wait_serial "ip:" 30 2>/dev/null; then
    log_warn "Device IP not found in serial log; using DEVICE_IP env var or 192.168.1.100"
fi
DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

# Wait for the device's HTTP server socket to be ready before attempting the POST.
wait_for_device_port "$DEVICE_IP" 8080 \
    || systest_fail "$TEST_ID" "Device http_listen port 8080 not reachable"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

log_info "POSTing to http://${DEVICE_IP}:8080/data ..."
curl -s -X POST "http://${DEVICE_IP}:8080/data" \
     -H "Content-Type: application/json" \
     -d '{"value":42}' \
     --max-time 15 \
    || systest_fail "$TEST_ID" "HTTP POST to device failed"

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No MQTT egress message after HTTP POST to device"

echo "$payload" | grep -q "42" \
    || systest_fail "$TEST_ID" "Expected value 42 in egress payload: $payload"

systest_pass "$TEST_ID"
