#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST075 — VPN CLI: "vpn status" on device with no WireGuard config
#
# Verifies the serial CLI vpn command works in the base case (no wireguard
# section in config). Expected output:
#   state: disabled
#   configured: no
#
# Requires serial console access (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST075"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST075_vpn_cli_status.json"

# ---------------------------------------------------------------------------
# Helper: send a console command and check NEW serial output for pattern.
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
# Step 1: vpn status — no wireguard config → disabled
# ---------------------------------------------------------------------------
log_info "Step 1: Checking 'vpn status' with no wireguard config..."
_serial_cmd_new "vpn status" "state: disabled" \
    || systest_fail "$TEST_ID" "'vpn status' did not report state: disabled"

sleep 1
tail -n 10 "$SERIAL_LOG" | grep -q "configured: no" \
    || systest_fail "$TEST_ID" "'vpn status' did not report configured: no"
log_info "VPN status confirmed: disabled, not configured."

# ---------------------------------------------------------------------------
# Step 2: vpn start — should fail (not configured)
# ---------------------------------------------------------------------------
log_info "Step 2: Checking 'vpn start' when not configured..."
_serial_cmd_new "vpn start" "no VPN configured" \
    || systest_fail "$TEST_ID" "'vpn start' did not report error for unconfigured VPN"
log_info "vpn start correctly rejected."

# ---------------------------------------------------------------------------
# Step 3: vpn stop — should succeed gracefully
# ---------------------------------------------------------------------------
log_info "Step 3: Checking 'vpn stop' when not running..."
_serial_cmd_new "vpn stop" "VPN stopped" \
    || systest_fail "$TEST_ID" "'vpn stop' did not succeed"
log_info "vpn stop succeeded."

systest_pass "$TEST_ID"
