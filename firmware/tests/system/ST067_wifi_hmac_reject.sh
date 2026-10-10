#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST067 — WiFi HMAC authentication: reject invalid HMAC on locked device
#
# Tests that a locked device rejects wifi set / wifi clear with an invalid HMAC.
#
# Flow:
#   1. wifi set (unlocked) → stores creds, reboots, device becomes LOCKED
#   2. After reboot: wifi set with wrong HMAC → "HMAC verification failed"
#   3. wifi clear with wrong HMAC → "HMAC verification failed"
#   4. wifi get → SSID unchanged, still locked
#
# Requires:
#   - Serial console access (--flash mode)
#   - .wifi_prov_key (hex-encoded ATECC slot 15 key) — only for SKIP guard
#     (the actual test uses a WRONG key to verify rejection)
#
# NOTE: This test does NOT require .wifi_prov_key to verify rejection —
# any wrong HMAC will be rejected. The guard is only to skip on devices
# without slot 15 provisioned (HMAC verify would behave unexpectedly).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST067"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TEST_SSID="ST067_net"
TEST_PASS="password123"
WRONG_HMAC="0000000000000000000000000000000000000000000000000000000000000000"

teardown() { systest_teardown; }
trap teardown EXIT

# WiFi CLI tests need factory state — suppress WiFi credential injection
export SKIP_WIFI_INJECT=1
systest_setup "ST065_wifi_cli.json"

# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------
_serial_send() {
    printf '%s\r\n' "$1" > "$DEVICE_PORT" 2>/dev/null || true
}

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
# Step 1: wifi set on unlocked device → lock it
# ---------------------------------------------------------------------------
log_info "Step 1: Setting WiFi credentials to lock device..."
BEFORE=$(wc -l < "$SERIAL_LOG" 2>/dev/null || echo 0)

_serial_send "wifi set"
_wait_serial_new "SSID:" 10 "$BEFORE" \
    || systest_fail "$TEST_ID" "No SSID prompt"
sleep 0.5

_serial_send "$TEST_SSID"
_wait_serial_new "Password:" 10 "$BEFORE" \
    || systest_fail "$TEST_ID" "No Password prompt"
sleep 0.5

_serial_send "$TEST_PASS"
_wait_serial_new "WiFi credentials saved" 15 "$BEFORE" \
    || systest_fail "$TEST_ID" "Credentials not saved on unlocked device"
log_info "Credentials saved, device rebooting..."

# ---------------------------------------------------------------------------
# Step 2: Wait for reboot
# ---------------------------------------------------------------------------
log_info "Step 2: Waiting for reboot..."
BEFORE_REBOOT=$(wc -l < "$SERIAL_LOG" 2>/dev/null || echo 0)

elapsed=0
while [ "$elapsed" -lt 90 ]; do
    if tail -n +"$((BEFORE_REBOOT + 1))" "$SERIAL_LOG" 2>/dev/null \
            | grep -q "\[SYSTEST\] pipeline ready"; then
        log_info "Device rebooted."
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done
[ "$elapsed" -ge 90 ] && systest_fail "$TEST_ID" "No pipeline ready after reboot"

sleep 3

# ---------------------------------------------------------------------------
# Step 3: wifi set with wrong HMAC → rejection
# ---------------------------------------------------------------------------
log_info "Step 3: Attempting 'wifi set' with wrong HMAC on locked device..."
BEFORE3=$(wc -l < "$SERIAL_LOG" 2>/dev/null || echo 0)

_serial_send "wifi set"
_wait_serial_new "SSID:" 10 "$BEFORE3" \
    || systest_fail "$TEST_ID" "No SSID prompt on locked device"
sleep 0.5

_serial_send "evil_network"
_wait_serial_new "Password:" 10 "$BEFORE3" \
    || systest_fail "$TEST_ID" "No Password prompt on locked device"
sleep 0.5

_serial_send "evil_pass"

# Device is LOCKED → must show Challenge: <nonce> then HMAC: prompt
_wait_serial_new "Challenge:" 10 "$BEFORE3" \
    || systest_fail "$TEST_ID" "No challenge nonce shown on locked device"
log_info "Challenge nonce displayed — device is locked."

_wait_serial_new "HMAC:" 5 "$BEFORE3" \
    || systest_fail "$TEST_ID" "No HMAC prompt after challenge"
sleep 0.5

# Send wrong HMAC
_serial_send "$WRONG_HMAC"

# Wait for rejection
_wait_serial_new "HMAC verification failed" 15 "$BEFORE3" \
    || systest_fail "$TEST_ID" "Wrong HMAC was not rejected"
log_info "Step 3 PASS: Wrong HMAC rejected for wifi set."

# ---------------------------------------------------------------------------
# Step 4: wifi clear with wrong HMAC → rejection
# ---------------------------------------------------------------------------
log_info "Step 4: Attempting 'wifi clear' with wrong HMAC on locked device..."
BEFORE4=$(wc -l < "$SERIAL_LOG" 2>/dev/null || echo 0)

_serial_send "wifi clear"

# wifi clear on locked device prompts for HMAC challenge
_wait_serial_new "Challenge:" 10 "$BEFORE4" \
    || systest_fail "$TEST_ID" "No challenge for 'wifi clear' on locked device"
_wait_serial_new "HMAC:" 5 "$BEFORE4" \
    || systest_fail "$TEST_ID" "No HMAC prompt for 'wifi clear'"
sleep 0.5

_serial_send "$WRONG_HMAC"

_wait_serial_new "HMAC verification failed" 15 "$BEFORE4" \
    || systest_fail "$TEST_ID" "Wrong HMAC was not rejected for wifi clear"
log_info "Step 4 PASS: Wrong HMAC rejected for wifi clear."

# ---------------------------------------------------------------------------
# Step 5: wifi get → credentials unchanged
# ---------------------------------------------------------------------------
log_info "Step 5: Verifying credentials unchanged after rejections..."
BEFORE5=$(wc -l < "$SERIAL_LOG" 2>/dev/null || echo 0)

_serial_send "wifi get"

_wait_serial_new "SSID:.*${TEST_SSID}" 10 "$BEFORE5" \
    || systest_fail "$TEST_ID" "SSID changed after rejected wifi set"

sleep 1
if tail -n +"$((BEFORE5 + 1))" "$SERIAL_LOG" 2>/dev/null \
        | grep -q "Locked: yes"; then
    log_info "Still locked — credentials unchanged."
else
    systest_fail "$TEST_ID" "Device no longer locked after rejections"
fi

systest_pass "$TEST_ID"
