#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST065 — WiFi CLI basic commands: scan, get (factory state), clear (noop)
#
# Tests the serial CLI wifi commands on a device in factory (UNLOCKED) state.
# No WiFi credentials are set in NVS, so NVS reads return "not set".
#
# Steps:
#   1. wifi get  → SSID: (not set in NVS), Locked: no
#   2. wifi scan → lists at least the scan header (may find 0 networks)
#   3. wifi clear → succeeds (no-op on unlocked device)
#   4. wifi get  → still shows (not set in NVS), Locked: no
#
# Requires serial console access (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST065"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

teardown() { systest_teardown; }
trap teardown EXIT

# WiFi CLI tests need factory state — suppress WiFi credential injection
export SKIP_WIFI_INJECT=1
systest_setup "ST065_wifi_cli.json"

# ---------------------------------------------------------------------------
# Helper: send a console command and wait for a response pattern.
# ---------------------------------------------------------------------------
_serial_cmd() {
    local cmd="$1"
    local response_pattern="$2"
    local timeout="${3:-${MQTT_RESULT_TIMEOUT:-30}}"

    log_info "Serial cmd: '$cmd'"
    printf '%s\r\n' "$cmd" > "$DEVICE_PORT" 2>/dev/null || true
    wait_serial "$response_pattern" "$timeout" \
        || { log_error "No response to '$cmd' (pattern: $response_pattern)"; return 1; }
}

# ---------------------------------------------------------------------------
# Helper: send a console command and check that a pattern appears in
# NEW serial log lines only (avoids matching stale output from earlier cmds).
# ---------------------------------------------------------------------------
_serial_cmd_new() {
    local cmd="$1"
    local response_pattern="$2"
    local timeout="${3:-${MQTT_RESULT_TIMEOUT:-30}}"
    local before_lines
    before_lines=$(wc -l < "$SERIAL_LOG" 2>/dev/null || echo 0)

    log_info "Serial cmd: '$cmd'"
    printf '%s\r\n' "$cmd" > "$DEVICE_PORT" 2>/dev/null || true

    local elapsed=0
    while [ "$elapsed" -lt "$timeout" ]; do
        if tail -n +"$((before_lines + 1))" "$SERIAL_LOG" 2>/dev/null \
                | grep -qE "$response_pattern"; then
            log_debug "_serial_cmd_new: found '$response_pattern' after ${elapsed}s"
            return 0
        fi
        sleep 1
        elapsed=$((elapsed + 1))
    done
    log_error "No response to '$cmd' (pattern: $response_pattern) in new output"
    return 1
}

# ---------------------------------------------------------------------------
# Step 1: wifi get — factory state
# ---------------------------------------------------------------------------
log_info "Step 1: Checking factory state with 'wifi get'..."
_serial_cmd_new "wifi get" "not set in NVS" \
    || systest_fail "$TEST_ID" "'wifi get' did not report SSID as not set"

# Verify Locked: no in the same output
sleep 1
tail -n 20 "$SERIAL_LOG" | grep -q "Locked: no" \
    || systest_fail "$TEST_ID" "'wifi get' did not report Locked: no"
log_info "Factory state confirmed: no SSID, unlocked."

# ---------------------------------------------------------------------------
# Step 2: wifi scan — verify command runs
# ---------------------------------------------------------------------------
log_info "Step 2: Running 'wifi scan'..."
_serial_cmd_new "wifi scan" "Scanning for WiFi networks" \
    || systest_fail "$TEST_ID" "'wifi scan' did not start scanning"

# Wait for scan to complete (either "Found N network(s)" or "No networks found")
sleep 5
if ! tail -n 30 "$SERIAL_LOG" | grep -qE "Found [0-9]+ network|No networks found"; then
    systest_fail "$TEST_ID" "'wifi scan' did not complete"
fi
log_info "WiFi scan completed."

# ---------------------------------------------------------------------------
# Step 3: wifi clear — no-op on unlocked device
# ---------------------------------------------------------------------------
log_info "Step 3: Running 'wifi clear' on unlocked device..."
_serial_cmd_new "wifi clear" "WiFi credentials cleared" \
    || systest_fail "$TEST_ID" "'wifi clear' failed on unlocked device"
log_info "Clear succeeded (no-op on factory state)."

# ---------------------------------------------------------------------------
# Step 4: wifi get — still factory state
# ---------------------------------------------------------------------------
log_info "Step 4: Verifying still in factory state after clear..."
_serial_cmd_new "wifi get" "not set in NVS" \
    || systest_fail "$TEST_ID" "'wifi get' after clear did not report SSID as not set"
log_info "Still in factory state after clear."

systest_pass "$TEST_ID"
