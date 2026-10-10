#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST077 — VPN disabled: wireguard section with enabled=false
#
# Boots with a wireguard config section that has "enabled":false.
# VPN should not attempt to connect. Serial log should show the
# disabled message. Pipelines should start normally.
#
# Requires serial console access (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST077"
INGRESS="gw/st077/in"
EGRESS="gw/st077/out"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST077_vpn_disabled.json"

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
            return 0
        fi
        sleep 1
        elapsed=$((elapsed + 1))
    done
    log_error "No response to '$cmd' (pattern: $response_pattern) in new output"
    return 1
}

# ---------------------------------------------------------------------------
# Step 1: Confirm VPN disabled log
# ---------------------------------------------------------------------------
log_info "Step 1: Checking serial for VPN disabled log..."
wait_serial "enabled=false.*VPN disabled" "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "VPN disabled log not seen"
log_info "VPN correctly disabled."

# ---------------------------------------------------------------------------
# Step 2: vpn status — disabled, not configured
# ---------------------------------------------------------------------------
log_info "Step 2: Checking 'vpn status'..."
_serial_cmd_new "vpn status" "state: disabled" \
    || systest_fail "$TEST_ID" "'vpn status' did not report disabled"
log_info "VPN status: disabled."

# ---------------------------------------------------------------------------
# Step 3: Pipeline still works normally
# ---------------------------------------------------------------------------
log_info "Step 3: Verifying pipeline operation..."
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"value":77}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message on egress — pipeline did not start"
echo "$payload" | grep -q "77" \
    || systest_fail "$TEST_ID" "Expected value 77, got: $payload"
log_info "Pipeline operational with VPN disabled."

systest_pass "$TEST_ID"
