#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST072 — Firmware OTA rejection: unreachable URL → download failure NACK
#
# Requires .ota_sign_privkey (ECDSA P-256 PEM) in tests/system/.
#
# Flow:
#   1. Boot with ota_broker config
#   2. Sign a dummy file to get a valid signature
#   3. Publish firmware_update with valid signature but unreachable URL
#   4. Expect NACK with "failed" status (HTTP download error)
#   5. Verify device is still running
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST072"
INGRESS="gw/st069/in"
EGRESS="gw/st069/out"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Guard: require ECDSA signing key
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
# Create a dummy file and sign it (signature won't matter since download fails)
# ---------------------------------------------------------------------------
DUMMY_FILE="${SYSTEST_TMP}/dummy_fw.bin"
dd if=/dev/urandom of="$DUMMY_FILE" bs=1024 count=1 2>/dev/null
SIGNATURE=$(python3 "${SCRIPT_DIR}/fw_sign_tool.py" "$DUMMY_FILE")

# ---------------------------------------------------------------------------
# Test: Publish firmware_update with unreachable URL
# ---------------------------------------------------------------------------
# Use a non-routable IP to guarantee connection failure (RFC 5737 TEST-NET)
BAD_URL="http://192.0.2.1:9999/nonexistent_firmware.bin"

log_info "Publishing firmware_update with unreachable URL..."
ack_file=$(mqtt_subscribe_bg "config/firmware_ack" 60)

PAYLOAD="{\"url\":\"${BAD_URL}\",\"signature\":\"${SIGNATURE}\"}"
mqtt_publish "config/firmware_update" "$PAYLOAD"

ack_payload=$(mqtt_wait_result "$ack_file" 60) \
    || systest_fail "$TEST_ID" "No ACK received on config/firmware_ack"

echo "$ack_payload" | grep -q '"failed"' \
    || systest_fail "$TEST_ID" "Expected 'failed' status for unreachable URL, got: $ack_payload"
log_info "NACK received: $ack_payload"

# ---------------------------------------------------------------------------
# Verify device is still running
# ---------------------------------------------------------------------------
log_info "Verifying device still running after download failure..."
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
sleep 2
mqtt_publish "$INGRESS" '{"value":789}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "Device not responding after firmware OTA failure"
echo "$payload" | grep -q '"value"' \
    || systest_fail "$TEST_ID" "Expected 'value' in passthrough, got: $payload"
log_info "Device still running: $payload"

systest_pass "$TEST_ID"
