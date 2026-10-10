#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# fw.sh — Build and/or flash any firmware target.
#
# Usage:
#   ./fw.sh build <target>                  build only
#   ./fw.sh flash <target> [PORT]           flash only (uses last build)
#   ./fw.sh build flash <target> [PORT]     build then flash
#   ./fw.sh flash build <target> [PORT]     same as above
#
# Targets:
#   firmware   Standard gateway firmware
#   systest    System test firmware
#   loadtest   Load test firmware (same binary as systest)
#   unittest   Unit test firmware
#
# Options:
#   --clean         Full clean before build
#   --monitor       Open serial monitor after flash
#   -p, --port PORT Device port (auto-detected if omitted)
#   -h, --help      Show this help
#
# Examples:
#   ./fw.sh build firmware
#   ./fw.sh flash systest /dev/ttyACM0
#   ./fw.sh build flash unittest --monitor
#   ./fw.sh build flash firmware --clean

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=tests/common_runner.sh
. "$REPO_ROOT/tests/common_runner.sh"

# ---------------------------------------------------------------------------
# Argument parsing
# ---------------------------------------------------------------------------

DO_BUILD=""
DO_FLASH=""
DO_MONITOR=""
FULL_CLEAN=""
TARGET=""
DEVICE_PORT=""

while [ $# -gt 0 ]; do
    case "$1" in
        build)      DO_BUILD=1 ;;
        flash)      DO_FLASH=1 ;;
        firmware|systest|loadtest|unittest)
            if [ -n "$TARGET" ]; then
                echo "Error: multiple targets specified ('$TARGET' and '$1')" >&2
                exit 1
            fi
            TARGET="$1"
            ;;
        --clean)    FULL_CLEAN=1 ;;
        --monitor)  DO_MONITOR=1 ;;
        -p|--port)
            shift
            DEVICE_PORT="$1"
            ;;
        /dev/tty*|COM[0-9]*)
            DEVICE_PORT="$1"
            ;;
        -h|--help)
            sed -n '2,/^$/s/^# \{0,2\}//p' "$0"
            exit 0
            ;;
        *)
            echo "Unknown argument: $1" >&2
            echo "Run '$0 --help' for usage." >&2
            exit 1
            ;;
    esac
    shift
done

# Validate
if [ -z "$DO_BUILD" ] && [ -z "$DO_FLASH" ]; then
    echo "Error: specify 'build', 'flash', or both." >&2
    echo "Run '$0 --help' for usage." >&2
    exit 1
fi

if [ -z "$TARGET" ]; then
    echo "Error: specify a target: firmware, systest, loadtest, unittest" >&2
    exit 1
fi

# ---------------------------------------------------------------------------
# Resolve build directory per target
# ---------------------------------------------------------------------------

case "$TARGET" in
    firmware)  BUILD_DIR="$REPO_ROOT" ;;
    systest)   BUILD_DIR="$REPO_ROOT/system_test" ;;
    loadtest)  BUILD_DIR="$REPO_ROOT/system_test" ;;
    unittest)  BUILD_DIR="$REPO_ROOT/tests/unit" ;;
esac

# ---------------------------------------------------------------------------
# Build
# ---------------------------------------------------------------------------

source_idf_env

if [ -n "$DO_BUILD" ]; then
    CLEAN_FLAG=""
    [ -n "$FULL_CLEAN" ] && CLEAN_FLAG="--fullclean"
    build_firmware "$BUILD_DIR" $CLEAN_FLAG
else
    echo "=== Skipping build ==="
fi

# ---------------------------------------------------------------------------
# Flash / Monitor
# ---------------------------------------------------------------------------

if [ -n "$DO_FLASH" ] || [ -n "$DO_MONITOR" ]; then
    detect_device_port --required
    echo "Device: $DEVICE_PORT"
fi

if [ -n "$DO_FLASH" ]; then
    flash_firmware "$BUILD_DIR" "$DEVICE_PORT"
    flash_wifi_nvs "$DEVICE_PORT"
fi

if [ -n "$DO_MONITOR" ]; then
    SERIAL_LOG="$REPO_ROOT/serial.log"
    echo "=== Opening monitor (Ctrl+] to exit) ==="
    echo "=== Logging to $SERIAL_LOG ==="
    cd "$BUILD_DIR"
    idf.py -p "$DEVICE_PORT" monitor 2>&1 | tee "$SERIAL_LOG"
fi

# ---------------------------------------------------------------------------
# Summary (build-only, no flash)
# ---------------------------------------------------------------------------

if [ -n "$DO_BUILD" ] && [ -z "$DO_FLASH" ] && [ -z "$DO_MONITOR" ]; then
    echo ""
    echo "Build complete ($TARGET)."
    echo "To flash:   $0 flash $TARGET"
    echo "To monitor: $0 flash $TARGET --monitor"
fi
