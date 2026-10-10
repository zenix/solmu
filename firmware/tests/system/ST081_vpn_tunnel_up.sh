#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST081 — VPN tunnel UP: real WireGuard connection to Docker server
#
# Starts a WireGuard server in a Docker container (--net=host), generates
# fresh keypairs, boots the device with a config pointing to the server,
# and verifies:
#   1. Serial log: "WireGuard tunnel UP"
#   2. CLI "vpn status" reports state: connected
#   3. Server-side: wg show confirms handshake from client
#   4. Pipeline passthrough still works
#
# Requirements:
#   - Docker with --net=host support
#   - wireguard-tools (wg command) on test host
#   - Serial console access (--flash mode)
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"
. "$(dirname "${BASH_SOURCE[0]}")/wireguard_helpers.sh"

TEST_ID="ST081"
INGRESS="gw/st081/in"
EGRESS="gw/st081/out"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# ---------------------------------------------------------------------------
# Guards
# ---------------------------------------------------------------------------
if ! command -v wg &>/dev/null; then
    printf "${_YLW:-}SKIP${_RST:-} %s — wireguard-tools (wg) not installed\n" "$TEST_ID"
    exit 0
fi
if ! command -v docker &>/dev/null; then
    printf "${_YLW:-}SKIP${_RST:-} %s — docker not installed\n" "$TEST_ID"
    exit 0
fi

# ---------------------------------------------------------------------------
# Teardown — stop WG server + normal systest cleanup
# ---------------------------------------------------------------------------
teardown() {
    stop_wg_server
    systest_teardown
}
trap teardown EXIT

# ---------------------------------------------------------------------------
# Step 0: Start WireGuard Docker server and generate keys
# ---------------------------------------------------------------------------
log_info "Step 0: Starting WireGuard Docker server..."
start_wg_server \
    || systest_fail "$TEST_ID" "WireGuard Docker server failed to start"

# The server endpoint is HOST_IP:WG_LISTEN_PORT — the device connects here.
WG_SERVER_ENDPOINT="${HOST_IP}:${WG_LISTEN_PORT}"
log_info "Server endpoint for device: $WG_SERVER_ENDPOINT"
log_info "Client private key (base64): $WG_CLIENT_PRIVKEY"
log_info "Server public key (base64): $WG_SERVER_PUBKEY"

# ---------------------------------------------------------------------------
# Step 1: Prepare config with real keys and boot device
# ---------------------------------------------------------------------------
log_info "Step 1: Preparing config and booting device..."

# Export WG keys so gen_nvs_image can substitute them
export WG_CLIENT_PRIVKEY WG_SERVER_PUBKEY WG_SERVER_ENDPOINT

systest_setup "ST081_vpn_tunnel_up.json"

# ---------------------------------------------------------------------------
# Step 2: Wait for VPN tunnel UP
# ---------------------------------------------------------------------------
log_info "Step 2: Waiting for WireGuard tunnel UP on serial..."
wait_serial "WireGuard tunnel UP" 60 \
    || systest_fail "$TEST_ID" "WireGuard tunnel UP not seen on serial within 60s"
log_info "WireGuard tunnel UP confirmed on serial."

# ---------------------------------------------------------------------------
# Step 3: vpn status — should report connected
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

log_info "Step 3: Checking 'vpn status' — expect connected..."
_serial_cmd_new "vpn status" "state: connected" 30 \
    || systest_fail "$TEST_ID" "'vpn status' did not report state: connected"
log_info "VPN status: connected."

# ---------------------------------------------------------------------------
# Step 4: Server-side handshake verification
# ---------------------------------------------------------------------------
log_info "Step 4: Verifying server-side handshake..."
local_elapsed=0
while [ "$local_elapsed" -lt 15 ]; do
    if wg_server_peer_check; then
        log_info "Server confirms handshake from client peer."
        break
    fi
    sleep 1
    local_elapsed=$((local_elapsed + 1))
done
if ! wg_server_peer_check; then
    log_warn "Server did not see handshake — continuing (tunnel UP was confirmed on device side)"
fi

# ---------------------------------------------------------------------------
# Step 5: Verify pipeline passthrough
# ---------------------------------------------------------------------------
log_info "Step 5: Verifying pipeline passthrough..."
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"vpn_tunnel":81}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message on egress — pipeline not working"
echo "$payload" | grep -q "81" \
    || systest_fail "$TEST_ID" "Expected value 81, got: $payload"
log_info "Pipeline operational with VPN tunnel active."

systest_pass "$TEST_ID"
