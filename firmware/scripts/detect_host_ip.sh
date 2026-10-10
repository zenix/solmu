#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# detect_host_ip.sh — Portable LAN IP detection for macOS and Linux.
#
# Usage (sourced):
#   . "$REPO_ROOT/scripts/detect_host_ip.sh"
#   detect_host_ip   → sets/exports HOST_IP
#
# Usage (direct execution):
#   export HOST_IP="$(bash scripts/detect_host_ip.sh --print)"

set -euo pipefail

detect_host_ip() {
    if [ -n "${HOST_IP:-}" ]; then
        return 0
    fi

    local ip=""

    case "$(uname)" in
        Darwin)
            # Try the default Wi-Fi interface first, then any active interface
            ip=$(ipconfig getifaddr en0 2>/dev/null || true)
            if [ -z "$ip" ]; then
                ip=$(ipconfig getifaddr en1 2>/dev/null || true)
            fi
            if [ -z "$ip" ]; then
                # Parse default route to find the outbound interface
                local iface
                iface=$(route -n get default 2>/dev/null | awk '/interface:/{print $2}' || true)
                [ -n "$iface" ] && ip=$(ipconfig getifaddr "$iface" 2>/dev/null || true)
            fi
            ;;
        *)
            # Linux: iproute2
            ip=$(ip route get 1 2>/dev/null | awk '{for(i=1;i<=NF;i++) if($i=="src") {print $(i+1); exit}}' || true)
            if [ -z "$ip" ]; then
                # Fallback: first non-loopback IPv4
                ip=$(hostname -I 2>/dev/null | awk '{print $1}' || true)
            fi
            ;;
    esac

    HOST_IP="${ip:-192.168.1.1}"
    export HOST_IP
}

if [ "${1:-}" = "--print" ]; then
    HOST_IP=""
    detect_host_ip
    echo "$HOST_IP"
fi
