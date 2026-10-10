#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# run_firmware.sh — build, flash, and monitor the base IoT Edge Gateway firmware.
#
# Usage:
#   ./run_firmware.sh                          build only
#   ./run_firmware.sh --flash [PORT]           build + flash
#   ./run_firmware.sh --flash --monitor [PORT] build + flash + monitor
#   ./run_firmware.sh --monitor [PORT]         monitor only (no build/flash)
#   ./run_firmware.sh --skip-build --flash     skip build, flash only
#   ./run_firmware.sh --clean                  full clean before build

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=tests/common_runner.sh
. "$REPO_ROOT/tests/common_runner.sh"

# ---------------------------------------------------------------------------
# Argument parsing
# ---------------------------------------------------------------------------

DO_FLASH=""
DO_MONITOR=""
SKIP_BUILD=""
FULL_CLEAN=""
DEVICE_PORT=""

while [ $# -gt 0 ]; do
    case "$1" in
        --flash)    DO_FLASH=1 ;;
        --monitor)  DO_MONITOR=1 ;;
        --skip-build) SKIP_BUILD=1 ;;
        --clean)    FULL_CLEAN=1 ;;
        /dev/tty*|/dev/cu.*|COM[0-9]*)
            DEVICE_PORT="$1"
            ;;
        -h|--help)
            sed -n '2,/^$/s/^# \{0,2\}//p' "$0"
            exit 0
            ;;
        *)
            echo "Unknown argument: $1" >&2
            exit 1
            ;;
    esac
    shift
done

# ---------------------------------------------------------------------------
# Build
# ---------------------------------------------------------------------------

# source_idf_env is a no-op when building via Docker (default).
# It is still attempted so native-IDF users get idf.py on PATH for flash/monitor.
source_idf_env 2>/dev/null || true

if [ -z "$SKIP_BUILD" ]; then
    CLEAN_FLAG=""
    [ -n "$FULL_CLEAN" ] && CLEAN_FLAG="--fullclean"
    build_firmware "$REPO_ROOT" $CLEAN_FLAG
else
    echo "=== Skipping build (--skip-build) ==="
fi

# ---------------------------------------------------------------------------
# Flash / Monitor
# ---------------------------------------------------------------------------

if [ -n "$DO_FLASH" ] || [ -n "$DO_MONITOR" ]; then
    detect_device_port
    echo "Device: $DEVICE_PORT"
fi

if [ -n "$DO_FLASH" ] && [ -n "$DO_MONITOR" ]; then
    flash_firmware "$REPO_ROOT" "$DEVICE_PORT"
    echo "=== Opening serial monitor (Ctrl+C to exit) ==="
    if command -v idf.py &>/dev/null && [ -n "${IDF_PATH:-}" ]; then
        cd "$REPO_ROOT" && idf.py -p "$DEVICE_PORT" monitor
    else
        python3 -m serial.tools.miniterm --eol CR "$DEVICE_PORT" 115200
    fi
elif [ -n "$DO_FLASH" ]; then
    flash_firmware "$REPO_ROOT" "$DEVICE_PORT"
elif [ -n "$DO_MONITOR" ]; then
    echo "=== Opening serial monitor (Ctrl+C to exit) ==="
    if command -v idf.py &>/dev/null && [ -n "${IDF_PATH:-}" ]; then
        cd "$REPO_ROOT" && idf.py -p "$DEVICE_PORT" monitor
    else
        python3 -m serial.tools.miniterm --eol CR "$DEVICE_PORT" 115200
    fi
else
    echo ""
    echo "Build complete. Firmware: $REPO_ROOT/build/iot_edge_gateway.bin"
    echo ""
    echo "Run options:"
    echo "  $0 --flash [PORT]             flash to device"
    echo "  $0 --flash --monitor [PORT]   flash and monitor"
    echo "  $0 --monitor [PORT]           monitor only"
    echo "  Add --skip-build to skip the build step"
    echo "  Add --clean for a full clean build"
fi
