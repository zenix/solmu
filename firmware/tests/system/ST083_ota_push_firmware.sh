#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST083 — Firmware OTA Push via HTTPS POST
#
# Requires .ota_sign_privkey (ECDSA P-256 PEM) in tests/system/.
#
# WARNING: This test causes the device to reboot. Run last or separately.
#
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST083"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Guard: require ECDSA signing key
if [ ! -f "$(_cred ota_sign_privkey)" ]; then
    printf "${_YLW:-}SKIP${_RST:-} %s — missing .ota_sign_privkey (ECDSA P-256 PEM key)\n" "$TEST_ID"
    exit 0
fi

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST083_ota_push_firmware.json"

# Wait for OTA push server to start
log_info "Waiting for OTA push server to start..."
wait_serial "OTA push server started on port 8081 \(HTTP\)" 60 \
    || systest_fail "$TEST_ID" "OTA push server did not start"

DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

# ---------------------------------------------------------------------------
# Step 1: Prepare the firmware binary
# ---------------------------------------------------------------------------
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

FW_TEST_BIN="${SYSTEST_TMP}/firmware_test.bin"
cp "$FW_BIN" "$FW_TEST_BIN"

# ---------------------------------------------------------------------------
# Step 2: Sign firmware
# ---------------------------------------------------------------------------
log_info "Signing firmware binary..."
SIGNATURE=$(python3 "${SCRIPT_DIR}/fw_sign_tool.py" "$FW_TEST_BIN")
log_info "Signature: ${SIGNATURE:0:20}..."

# ---------------------------------------------------------------------------
# Step 3: Push firmware via curl
# ---------------------------------------------------------------------------
log_info "Pushing firmware to gateway via HTTP..."
# Run curl in the background so we can wait for serial
HTTP_CODE=$(curl -k -s -o /dev/null -w "%{http_code}" -X POST \
    -H "X-Signature: $SIGNATURE" \
    -H "Content-Type: application/octet-stream" \
    --data-binary @"$FW_TEST_BIN" \
    "http://${DEVICE_IP}:8081/ota/firmware") || true

if [ "$HTTP_CODE" != "200" ]; then
    systest_fail "$TEST_ID" "curl push failed with HTTP code $HTTP_CODE"
fi
log_info "Push successful, HTTP 200 OK received"

# ---------------------------------------------------------------------------
# Step 4: Wait for serial to show reboot or OTA complete message
# ---------------------------------------------------------------------------
wait_serial "Firmware OTA successful. Rebooting" 120 \
    || systest_fail "$TEST_ID" "Did not see OTA completion in serial log"

systest_pass "$TEST_ID"
