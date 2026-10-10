#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST070 — Firmware OTA rejection: no signature field → NACK
#
# Requires .ota_sign_privkey (ECDSA P-256 PEM) in tests/system/.
# (needed for the test guard — we skip if no key since FW OTA tests are grouped)
#
# Flow:
#   1. Boot with ota_broker config
#   2. Publish firmware_update WITHOUT signature field
#   3. Expect NACK (ATECC present but no signature → rejection)
#   4. Verify device is still running (no reboot)
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST070"
INGRESS="gw/st069/in"
EGRESS="gw/st069/out"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Guard: require ECDSA signing key (skip if FW OTA tests aren't set up)
if [ ! -f "$(_cred ota_sign_privkey)" ]; then
    printf "${_YLW:-}SKIP${_RST:-} %s — missing .ota_sign_privkey (ECDSA P-256 PEM key)\n" "$TEST_ID"
    exit 0
fi

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST069_fw_ota.json"

# Wait for firmware OTA MQTT client to connect.
log_info "Waiting for firmware OTA MQTT connection..."
wait_serial "Firmware OTA MQTT connected, subscribing to config/firmware_update" "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Firmware OTA MQTT client did not connect"

# ---------------------------------------------------------------------------
# Serve a dummy firmware file (needed for the URL to be valid)
# ---------------------------------------------------------------------------
HTTP_DIR="${SYSTEST_TMP}/fw_http_root"
mkdir -p "$HTTP_DIR"
dd if=/dev/urandom of="$HTTP_DIR/firmware.bin" bs=1024 count=32 2>/dev/null
start_http_server "$HTTP_DIR" "$HTTP_SERVER_PORT"
FW_URL="http://${HOST_IP}:${HTTP_SERVER_PORT}/firmware.bin"

# ---------------------------------------------------------------------------
# Test: Publish firmware_update WITHOUT signature
# ---------------------------------------------------------------------------
log_info "Publishing firmware_update without signature field..."
ack_file=$(mqtt_subscribe_bg "config/firmware_ack" "$MQTT_RESULT_TIMEOUT")

PAYLOAD="{\"url\":\"${FW_URL}\"}"
mqtt_publish "config/firmware_update" "$PAYLOAD"

ack_payload=$(mqtt_wait_result "$ack_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No ACK received on config/firmware_ack"

echo "$ack_payload" | grep -q '"failed"' \
    || systest_fail "$TEST_ID" "Expected 'failed' status in NACK, got: $ack_payload"
log_info "NACK received: $ack_payload"

# ---------------------------------------------------------------------------
# Verify device is still running (pipeline functional)
# ---------------------------------------------------------------------------
log_info "Verifying device still running after rejection..."
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT" || true
sleep 2
mqtt_publish "$INGRESS" '{"value":123}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "Device not responding after firmware OTA rejection"
echo "$payload" | grep -q '"value"' \
    || systest_fail "$TEST_ID" "Expected 'value' in passthrough, got: $payload"
log_info "Device still running: $payload"

systest_pass "$TEST_ID"
