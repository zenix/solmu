#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# detect_serial_port.sh — Portable serial port detection for ESP32 (macOS + Linux).
#
# Usage (sourced):
#   . "$REPO_ROOT/scripts/detect_serial_port.sh"
#   detect_device_port [--required]   → sets/exports DEVICE_PORT
#
# Usage (direct execution for env var export in subshells):
#   export DEVICE_PORT="$(REPO_ROOT=... bash scripts/detect_serial_port.sh)"

set -euo pipefail

detect_device_port() {
    local required=0
    [ "${1:-}" = "--required" ] && required=1

    if [ -n "${DEVICE_PORT:-}" ]; then
        return 0
    fi

    local p
    # macOS: USB CDC devices enumerate as /dev/cu.* (use cu, not tty, for non-blocking read)
    # Linux: USB CDC/ACM → /dev/ttyACM*, USB-Serial → /dev/ttyUSB*
    for p in \
        /dev/cu.usbmodem* \
        /dev/cu.usbserial* \
        /dev/cu.SLAB_USBtoUART* \
        /dev/cu.wchusbserial* \
        /dev/ttyACM* \
        /dev/ttyUSB*; do
        [ -r "$p" ] || continue
        DEVICE_PORT="$p"
        export DEVICE_PORT
        return 0
    done

    if [ "$required" -eq 1 ]; then
        echo "ERROR: No ESP32 device found. Connect your board or set DEVICE_PORT." >&2
        echo "  macOS example:  export DEVICE_PORT=/dev/cu.usbmodem101" >&2
        echo "  Linux example:  export DEVICE_PORT=/dev/ttyACM0" >&2
        exit 1
    fi

    # Sensible per-platform fallback (for build-only paths that never actually flash)
    case "$(uname)" in
        Darwin) DEVICE_PORT="/dev/cu.usbmodem101" ;;
        *)      DEVICE_PORT="${IDF_PORT:-/dev/ttyUSB0}" ;;
    esac
    export DEVICE_PORT
}

# Allow direct execution so callers can do:
#   DEVICE_PORT=$(bash scripts/detect_serial_port.sh --print)
if [ "${1:-}" = "--print" ]; then
    DEVICE_PORT=""
    detect_device_port
    echo "$DEVICE_PORT"
fi
