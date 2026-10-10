#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# start_serial_proxy.sh — Expose a USB-serial port over RFC 2217 (TCP).
#
# Used by run_system_tests_docker.sh and run_load_tests_docker.sh on macOS,
# where Docker Desktop cannot pass /dev/cu.* devices into containers.
# The runner container connects via rfc2217://host.docker.internal:<port>.
#
# Usage:
#   . "$REPO_ROOT/scripts/start_serial_proxy.sh"
#   start_serial_proxy /dev/cu.usbmodem101   # starts daemon, exports PROXY_PID
#   stop_serial_proxy                        # kills daemon
#
# Requires: esp_rfc2217_server.py (ships with esptool pip package)
# Install:  pipx install esptool  OR  pip3 install esptool

set -euo pipefail

SERIAL_PROXY_PORT="${SERIAL_PROXY_PORT:-54321}"
PROXY_PID=""
PROXY_LOG=""

start_serial_proxy() {
    local device="$1"

    if ! command -v esp_rfc2217_server.py &>/dev/null; then
        echo "ERROR: esp_rfc2217_server.py not found." >&2
        echo "  Install with: pipx install esptool  or  pip3 install esptool" >&2
        exit 1
    fi

    local tmp_dir="${REPO_ROOT:-.}/.systest_tmp"
    mkdir -p "$tmp_dir"
    PROXY_LOG="${tmp_dir}/serial_proxy.log"

    echo "[proxy] Starting RFC 2217 serial proxy: $device → TCP :${SERIAL_PROXY_PORT}"
    # Use 'esp_rfc2217_server' (preferred) or fall back to the deprecated .py form.
    local server_cmd="esp_rfc2217_server"
    command -v esp_rfc2217_server &>/dev/null || server_cmd="esp_rfc2217_server.py"
    $server_cmd -p "$SERIAL_PROXY_PORT" "$device" \
        >"$PROXY_LOG" 2>&1 &
    PROXY_PID=$!

    # Wait up to 5 s for the proxy to be listening
    local wait=0
    while [ "$wait" -lt 10 ]; do
        if nc -z 127.0.0.1 "$SERIAL_PROXY_PORT" 2>/dev/null; then
            echo "[proxy] RFC 2217 proxy ready (pid $PROXY_PID, port $SERIAL_PROXY_PORT)"
            return 0
        fi
        # Check proxy didn't die immediately
        if ! kill -0 "$PROXY_PID" 2>/dev/null; then
            echo "ERROR: esp_rfc2217_server.py exited early. Log:" >&2
            cat "$PROXY_LOG" >&2 || true
            exit 1
        fi
        sleep 0.5
        wait=$(( wait + 1 ))
    done

    echo "ERROR: RFC 2217 proxy did not start listening on :${SERIAL_PROXY_PORT}" >&2
    echo "--- serial_proxy.log ---" >&2
    cat "$PROXY_LOG" >&2 || true
    echo "--- end log ---" >&2
    echo "Tip: check if the serial port is already open by another app." >&2
    exit 1
}

stop_serial_proxy() {
    if [ -n "${PROXY_PID:-}" ] && kill -0 "$PROXY_PID" 2>/dev/null; then
        echo "[proxy] Stopping serial proxy (pid $PROXY_PID)"
        kill "$PROXY_PID" 2>/dev/null || true
        wait "$PROXY_PID" 2>/dev/null || true
        PROXY_PID=""
    fi
}
