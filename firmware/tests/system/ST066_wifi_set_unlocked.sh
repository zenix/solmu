#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST066 — WiFi set on UNLOCKED device: store credentials, verify lock + reboot
#
# Tests the full wifi set flow on an unlocked (factory) device:
#   1. wifi set → interactive: send SSID + password → device stores, locks, reboots
#   2. After reboot: wifi get → shows SSID + Locked: yes
#
# Uses a bogus SSID ("ST066_test_net") — WiFi won't connect but device still
# boots and serial CLI remains accessible.
#
# After reboot we do NOT call systest_setup / wait_firmware_ready again;
# instead we wait for the "[SYSTEST] pipeline ready" sentinel in serial output,
# which appears regardless of WiFi connection status.
#
# Requires serial console access (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST066"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TEST_SSID="ST066_test_net"
TEST_PASS="s3cret_pw!"

teardown() { systest_teardown; }
trap teardown EXIT

# WiFi CLI tests need factory state — suppress WiFi credential injection
export SKIP_WIFI_INJECT=1
systest_setup "ST065_wifi_cli.json"

# ---------------------------------------------------------------------------
# Helper: send text to device serial (no wait)
# ---------------------------------------------------------------------------
_serial_send() {
    printf '%s\r\n' "$1" > "$DEVICE_PORT" 2>/dev/null || true
}

# ---------------------------------------------------------------------------
# Helper: wait for pattern in NEW serial lines
# ---------------------------------------------------------------------------
_wait_serial_new() {
    local pattern="$1"
    local timeout="${2:-${MQTT_RESULT_TIMEOUT:-30}}"
    local before_lines="$3"

    local elapsed=0
    while [ "$elapsed" -lt "$timeout" ]; do
        if tail -n +"$((before_lines + 1))" "$SERIAL_LOG" 2>/dev/null \
                | grep -qE "$pattern"; then
            return 0
        fi
        sleep 1
        elapsed=$((elapsed + 1))
    done
    return 1
}

# ---------------------------------------------------------------------------
# Step 1: wifi set on unlocked device (interactive)
# ---------------------------------------------------------------------------
log_info "Step 1: Setting WiFi credentials on unlocked device..."
BEFORE=$(wc -l < "$SERIAL_LOG" 2>/dev/null || echo 0)

_serial_send "wifi set"

# Wait for SSID prompt
_wait_serial_new "SSID:" 10 "$BEFORE" \
    || systest_fail "$TEST_ID" "Device did not prompt for SSID"
sleep 0.5

# Send SSID
_serial_send "$TEST_SSID"

# Wait for Password prompt
_wait_serial_new "Password:" 10 "$BEFORE" \
    || systest_fail "$TEST_ID" "Device did not prompt for Password"
sleep 0.5

# Send password
_serial_send "$TEST_PASS"

# Device is UNLOCKED, so no HMAC challenge — should go straight to save + reboot
_wait_serial_new "WiFi credentials saved" 15 "$BEFORE" \
    || systest_fail "$TEST_ID" "Device did not confirm credentials saved"

log_info "Credentials saved, device is rebooting..."

# ---------------------------------------------------------------------------
# Step 2: Wait for device to reboot and reach pipeline ready
# ---------------------------------------------------------------------------
log_info "Step 2: Waiting for device to reboot..."

# The reboot may take a while — wait for the gateway ready sentinel.
# Use wait_serial (searches entire log) since the reboot adds new output.
# But we need NEW "[SYSTEST] pipeline ready" after the reboot, not the initial one.
BEFORE_REBOOT=$(wc -l < "$SERIAL_LOG" 2>/dev/null || echo 0)

# Wait up to 90 seconds for "[SYSTEST] pipeline ready" in new lines
elapsed=0
while [ "$elapsed" -lt 90 ]; do
    if tail -n +"$((BEFORE_REBOOT + 1))" "$SERIAL_LOG" 2>/dev/null \
            | grep -q "\[SYSTEST\] pipeline ready"; then
        log_info "Device rebooted and pipeline ready."
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done
if [ "$elapsed" -ge 90 ]; then
    systest_fail "$TEST_ID" "Device did not reach pipeline ready after reboot"
fi

# Wait for serial CLI to be ready
sleep 3

# Also verify device tried to connect to our bogus SSID from NVS
if tail -n +"$((BEFORE_REBOOT + 1))" "$SERIAL_LOG" 2>/dev/null \
        | grep -q "Connecting to SSID: ${TEST_SSID}"; then
    log_info "Device attempted connection to NVS SSID: $TEST_SSID"
else
    # Check the source is NVS
    if tail -n +"$((BEFORE_REBOOT + 1))" "$SERIAL_LOG" 2>/dev/null \
            | grep -q "source: NVS"; then
        log_info "Device loaded credentials from NVS"
    else
        log_warn "Could not confirm NVS credential loading in serial log"
    fi
fi

# ---------------------------------------------------------------------------
# Step 3: wifi get — verify stored SSID and locked state
# ---------------------------------------------------------------------------
log_info "Step 3: Verifying stored credentials with 'wifi get'..."
BEFORE2=$(wc -l < "$SERIAL_LOG" 2>/dev/null || echo 0)

_serial_send "wifi get"

_wait_serial_new "SSID:.*${TEST_SSID}" 10 "$BEFORE2" \
    || systest_fail "$TEST_ID" "'wifi get' did not show SSID: $TEST_SSID"

sleep 1
if tail -n +"$((BEFORE2 + 1))" "$SERIAL_LOG" 2>/dev/null \
        | grep -q "Locked: yes"; then
    log_info "Device reports Locked: yes"
else
    systest_fail "$TEST_ID" "'wifi get' did not report Locked: yes"
fi

log_info "WiFi credentials stored and device locked after first provision."

systest_pass "$TEST_ID"
