#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST076 — VPN CLI: "vpn status" on device with WireGuard config
#
# Boots with a wireguard section in the config (unreachable peer at 192.0.2.1).
# The VPN will be configured but unable to connect.
#
# Expected:
#   state: connecting (or waiting_wifi / error — anything except disabled)
#   configured: yes
#   peer: 192.0.2.1:51820
#
# Also verifies that pipelines start normally despite VPN connect timeout.
#
# Requires serial console access (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST076"
INGRESS="gw/st076/in"
EGRESS="gw/st076/out"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST076_vpn_cli_configured.json"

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
# Step 1: Wait for VPN init log (device boots and parses wireguard config)
# ---------------------------------------------------------------------------
log_info "Step 1: Waiting for VPN init on serial..."
wait_serial "VPN configured.*192.0.2.1" "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "VPN init log not seen on serial"
log_info "VPN init confirmed."

# ---------------------------------------------------------------------------
# Step 2: vpn status — should be configured
# ---------------------------------------------------------------------------
log_info "Step 2: Checking 'vpn status'..."
_serial_cmd_new "vpn status" "configured: yes" \
    || systest_fail "$TEST_ID" "'vpn status' did not report configured: yes"

sleep 1
tail -n 10 "$SERIAL_LOG" | grep -q "peer: 192.0.2.1:51820" \
    || systest_fail "$TEST_ID" "'vpn status' did not report correct peer endpoint"
log_info "VPN status: configured with correct peer."

# ---------------------------------------------------------------------------
# Step 3: Verify pipelines start despite VPN timeout
#   (connect_timeout_sec=10 in config, pipelines should proceed)
# ---------------------------------------------------------------------------
log_info "Step 3: Verifying pipeline starts despite VPN timeout..."
wait_serial "VPN connect timeout" 30 \
    || wait_serial "\[SYSTEST\] pipeline ready" 30 \
    || systest_fail "$TEST_ID" "Neither VPN timeout nor pipeline ready seen"

# Verify basic pipeline operation
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"value":76}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message on egress — pipeline did not start after VPN timeout"
echo "$payload" | grep -q "76" \
    || systest_fail "$TEST_ID" "Expected value 76, got: $payload"
log_info "Pipeline operational despite VPN timeout."

systest_pass "$TEST_ID"
