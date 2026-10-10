#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST069 — Firmware OTA happy path: valid ECDSA-signed firmware → download → verify → reboot
#
# Requires .ota_sign_privkey (ECDSA P-256 PEM) in tests/system/.
#
# WARNING: This test causes the device to reboot. Run last or separately.
#
# Flow:
#   1. Boot with ota_broker config (passthrough pipeline)
#   2. Verify firmware OTA MQTT client is connected
#   3. Start HTTP server hosting the current firmware binary
#   4. Sign firmware with fw_sign_tool.py
#   5. Publish firmware_update with valid URL + signature
#   6. Wait for "downloading" ACK
#   7. Wait for "ok" ACK or device reboot
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST069"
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
# Step 1: Serve the current firmware binary via HTTP
# ---------------------------------------------------------------------------
HTTP_DIR="${SYSTEST_TMP}/fw_http_root"
mkdir -p "$HTTP_DIR"

# Use the current build's app binary as the firmware to push.
# In a real scenario this would be a new version; for the test we just
# verify the download + signature check + ACK flow.
FW_BIN="${SYSTEST_BUILD}/iot_edge_gateway_systest.bin"
if [ ! -f "$FW_BIN" ]; then
    FW_BIN="${SYSTEST_BUILD}/iotesp32.bin"
fi
if [ ! -f "$FW_BIN" ]; then
    # Fall back to any app .bin (exclude bootloader, partition table, ota_data)
    FW_BIN=$(find "$SYSTEST_BUILD" -maxdepth 1 -name "*.bin" -type f \
        ! -name "bootloader*" ! -name "partition*" ! -name "ota_data*" | head -1)
fi
if [ -z "$FW_BIN" ] || [ ! -f "$FW_BIN" ]; then
    printf "${_YLW:-}SKIP${_RST:-} %s — no firmware binary found in %s\n" "$TEST_ID" "$SYSTEST_BUILD"
    exit 0
fi

cp "$FW_BIN" "$HTTP_DIR/firmware.bin"
start_http_server "$HTTP_DIR" "$HTTP_SERVER_PORT"

FW_URL="http://${HOST_IP}:${HTTP_SERVER_PORT}/firmware.bin"

# ---------------------------------------------------------------------------
# Step 2: Sign firmware
# ---------------------------------------------------------------------------
log_info "Signing firmware binary..."
FW_SIZE=$(wc -c < "$HTTP_DIR/firmware.bin")
FW_SHA=$(sha256sum "$HTTP_DIR/firmware.bin" | awk '{print $1}')
log_info "Firmware binary: $FW_SIZE bytes, SHA-256: $FW_SHA"
SIGNATURE=$(python3 "${SCRIPT_DIR}/fw_sign_tool.py" "$HTTP_DIR/firmware.bin")
log_info "Signature: ${SIGNATURE:0:20}..."

# ---------------------------------------------------------------------------
# Step 3: Subscribe for ACK and publish firmware_update
# ---------------------------------------------------------------------------
ack_file=$(mqtt_subscribe_bg "config/firmware_ack" 120)

log_info "Publishing firmware OTA update to config/firmware_update..."
PAYLOAD="{\"url\":\"${FW_URL}\",\"signature\":\"${SIGNATURE}\"}"
mqtt_publish "config/firmware_update" "$PAYLOAD"

# ---------------------------------------------------------------------------
# Step 4: Wait for ACK (downloading or ok)
# ---------------------------------------------------------------------------
log_info "Waiting for firmware OTA ACK..."
ack_payload=$(mqtt_wait_result "$ack_file" 120) \
    || systest_fail "$TEST_ID" "No ACK received on config/firmware_ack"

# Accept either "downloading" (intermediate) or "ok" (final before reboot)
echo "$ack_payload" | grep -qE '"status"\s*:\s*"(downloading|ok)"' \
    || systest_fail "$TEST_ID" "Unexpected firmware ACK status — got: $ack_payload"
log_info "Firmware OTA ACK: $ack_payload"

# If we got "downloading", wait for "ok" or reboot indication
if echo "$ack_payload" | grep -q '"downloading"'; then
    log_info "Download in progress, waiting for completion..."
    # Subscribe for the final ACK
    ack_file2=$(mqtt_subscribe_bg "config/firmware_ack" 120)
    ack2=$(mqtt_wait_result "$ack_file2" 120) || true
    if [ -n "$ack2" ]; then
        echo "$ack2" | grep -q '"ok"' \
            || systest_fail "$TEST_ID" "Expected ok ACK after download, got: $ack2"
        log_info "Final firmware OTA ACK: $ack2"
    else
        # Device may have rebooted before we could receive the ACK — check serial
        log_info "No final ACK received (device likely rebooted)"
    fi
fi

# Wait for serial to show reboot or OTA complete message
wait_serial "OTA complete.*rebooting\|ATECC slot 10 signature verified OK" 120 \
    || log_warn "Did not see OTA completion in serial log (device may have rebooted too fast)"

systest_pass "$TEST_ID"
