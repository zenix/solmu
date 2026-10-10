#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST068 — WiFi HMAC authentication: accept valid HMAC on locked device
#
# Tests that a locked device accepts wifi clear with a valid HMAC.
#
# Flow:
#   1. wifi set (unlocked) → stores creds, reboots, device becomes LOCKED
#   2. After reboot: wifi clear with valid HMAC → accepted, unlocked
#   3. wifi get → (not set in NVS), Locked: no
#
# Requires:
#   - Serial console access (--flash mode)
#   - .wifi_prov_key (hex-encoded ATECC slot 15 key) in tests/system/
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST068"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TEST_SSID="ST068_net"
TEST_PASS="pass068"

# Guard: require WiFi provisioning HMAC key (ATECC slot 15)
if [ ! -f "$(_cred wifi_prov_key)" ]; then
    printf "${_YLW:-}SKIP${_RST:-} %s — missing .wifi_prov_key (ATECC slot 15 hex key)\n" "$TEST_ID"
    exit 0
fi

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

# Extract a value from new serial log lines matching a pattern.
# Usage: value=$(_capture_serial_new "Challenge: " "[0-9a-f]+" "$BEFORE")
_capture_serial_new() {
    local prefix_pattern="$1"
    local capture_pattern="$2"
    local before_lines="$3"
    local timeout="${4:-${MQTT_RESULT_TIMEOUT:-30}}"
    local elapsed=0

    while [ "$elapsed" -lt "$timeout" ]; do
        local match
        match=$(tail -n +"$((before_lines + 1))" "$SERIAL_LOG" 2>/dev/null \
            | grep -oE "${prefix_pattern}${capture_pattern}" \
            | head -1 \
            | sed "s/${prefix_pattern}//" || true)
        if [ -n "$match" ]; then
            echo "$match"
            return 0
        fi
        sleep 1
        elapsed=$((elapsed + 1))
    done
    return 1
}

# ---------------------------------------------------------------------------
# Step 1: wifi set (unlocked) → lock the device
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
    || systest_fail "$TEST_ID" "Credentials not saved"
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
# Step 3: wifi clear with valid HMAC → accepted
# ---------------------------------------------------------------------------
log_info "Step 3: Clearing credentials with valid HMAC on locked device..."
BEFORE3=$(wc -l < "$SERIAL_LOG" 2>/dev/null || echo 0)

_serial_send "wifi clear"

# wifi clear on locked device shows challenge
_wait_serial_new "Challenge:" 10 "$BEFORE3" \
    || systest_fail "$TEST_ID" "No challenge for 'wifi clear' on locked device"

# Capture the nonce
NONCE=$(_capture_serial_new "Challenge: " "[0-9a-f]+" "$BEFORE3" 5) \
    || systest_fail "$TEST_ID" "Could not capture challenge nonce"
log_info "Challenge nonce: $NONCE"

_wait_serial_new "HMAC:" 5 "$BEFORE3" \
    || systest_fail "$TEST_ID" "No HMAC prompt"

# Compute valid HMAC: HMAC-SHA256(slot15_key, nonce || ssid || "")
# wifi clear uses current SSID + empty password for the challenge data
HMAC_DATA="${NONCE}${TEST_SSID}"
VALID_HMAC=$(python3 -c "
import hmac, hashlib
key = bytes.fromhex(open('$(_cred wifi_prov_key)').read().strip())
data = bytes.fromhex('${NONCE}') + '${TEST_SSID}'.encode() + b''
print(hmac.new(key, data, hashlib.sha256).hexdigest())
")
log_info "Computed HMAC: $VALID_HMAC"

sleep 0.5
_serial_send "$VALID_HMAC"

# Wait for success
_wait_serial_new "WiFi credentials cleared" 15 "$BEFORE3" \
    || systest_fail "$TEST_ID" "Valid HMAC was not accepted for wifi clear"
log_info "Step 3 PASS: Valid HMAC accepted — credentials cleared."

# ---------------------------------------------------------------------------
# Step 4: wifi get → unlocked, no credentials
# ---------------------------------------------------------------------------
log_info "Step 4: Verifying device is unlocked and credentials cleared..."
BEFORE4=$(wc -l < "$SERIAL_LOG" 2>/dev/null || echo 0)

_serial_send "wifi get"

_wait_serial_new "not set in NVS" 10 "$BEFORE4" \
    || systest_fail "$TEST_ID" "'wifi get' did not report SSID as not set after clear"

sleep 1
if tail -n +"$((BEFORE4 + 1))" "$SERIAL_LOG" 2>/dev/null \
        | grep -q "Locked: no"; then
    log_info "Device is unlocked."
else
    systest_fail "$TEST_ID" "Device still locked after valid HMAC clear"
fi

systest_pass "$TEST_ID"
