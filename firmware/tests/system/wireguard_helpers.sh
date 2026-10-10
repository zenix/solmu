#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# wireguard_helpers.sh — Docker-based WireGuard server for system tests.
#
# Provides start_wg_server / stop_wg_server and exports:
#   WG_SERVER_PRIVKEY, WG_SERVER_PUBKEY
#   WG_CLIENT_PRIVKEY, WG_CLIENT_PUBKEY
#   WG_SERVER_ADDR     (10.99.0.1)
#   WG_CLIENT_ADDR     (10.99.0.2)
#   WG_LISTEN_PORT     (51820)
#
# Requires: docker, wg (wireguard-tools)

set -euo pipefail

WG_CONTAINER_NAME="systest_wg_server"
WG_SERVER_ADDR="10.99.0.1"
WG_CLIENT_ADDR="10.99.0.2"
WG_LISTEN_PORT="${WG_LISTEN_PORT:-51820}"
WG_SUBNET="10.99.0.0/24"

# Generate WireGuard keypairs (requires wg from wireguard-tools).
_wg_generate_keys() {
    WG_SERVER_PRIVKEY=$(wg genkey)
    WG_SERVER_PUBKEY=$(echo "$WG_SERVER_PRIVKEY" | wg pubkey)
    WG_CLIENT_PRIVKEY=$(wg genkey)
    WG_CLIENT_PUBKEY=$(echo "$WG_CLIENT_PRIVKEY" | wg pubkey)

    export WG_SERVER_PRIVKEY WG_SERVER_PUBKEY
    export WG_CLIENT_PRIVKEY WG_CLIENT_PUBKEY
}

# start_wg_server
# Starts a WireGuard server in a Docker container with --net=host.
# Generates fresh keypairs each run.
start_wg_server() {
    _wg_generate_keys

    log_info "Starting WireGuard Docker server (port $WG_LISTEN_PORT)..."
    log_debug "Server pubkey: $WG_SERVER_PUBKEY"
    log_debug "Client pubkey: $WG_CLIENT_PUBKEY"

    # Stop any leftover container
    docker rm -f "$WG_CONTAINER_NAME" 2>/dev/null || true

    # Run Alpine container with wireguard-tools, configure wg0 interface
    docker run -d \
        --name "$WG_CONTAINER_NAME" \
        --net=host \
        --cap-add=NET_ADMIN \
        --cap-add=SYS_MODULE \
        alpine:3.21 \
        sh -c "
            apk add --no-cache wireguard-tools iptables ip6tables >/dev/null 2>&1
            ip link add wg0 type wireguard
            ip addr add ${WG_SERVER_ADDR}/24 dev wg0
            wg set wg0 \
                listen-port ${WG_LISTEN_PORT} \
                private-key <(echo '${WG_SERVER_PRIVKEY}') \
                peer '${WG_CLIENT_PUBKEY}' \
                    allowed-ips ${WG_CLIENT_ADDR}/32
            ip link set wg0 up
            echo 'WireGuard server ready'
            # Keep container alive, print peer status periodically
            while true; do sleep 30; wg show wg0 2>/dev/null || true; done
        " >/dev/null 2>&1

    # Wait for the interface to come up
    local elapsed=0
    while [ "$elapsed" -lt 15 ]; do
        if docker logs "$WG_CONTAINER_NAME" 2>&1 | grep -q "WireGuard server ready"; then
            log_info "WireGuard server ready (${WG_SERVER_ADDR}, port ${WG_LISTEN_PORT})"
            return 0
        fi
        sleep 1
        elapsed=$((elapsed + 1))
    done

    log_error "WireGuard server did not start within 15s"
    docker logs "$WG_CONTAINER_NAME" 2>&1 | tail -20 >&2
    return 1
}

# stop_wg_server
# Removes the WireGuard Docker container and cleans up the wg0 interface.
stop_wg_server() {
    docker rm -f "$WG_CONTAINER_NAME" 2>/dev/null || true
    # The --net=host container creates wg0 on the host; clean it up
    ip link del wg0 2>/dev/null || true
    log_debug "WireGuard server stopped."
}

# wg_server_peer_check
# Returns 0 if the server has seen a handshake from the client peer.
wg_server_peer_check() {
    local output
    output=$(docker exec "$WG_CONTAINER_NAME" wg show wg0 latest-handshakes 2>/dev/null || echo "")
    if [ -z "$output" ]; then
        return 1
    fi
    # wg show outputs: <pubkey>\t<timestamp>
    # If timestamp is 0, no handshake yet
    local ts
    ts=$(echo "$output" | awk '{print $2}' | head -1)
    [ -n "$ts" ] && [ "$ts" != "0" ]
}
