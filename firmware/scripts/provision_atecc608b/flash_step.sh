#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# Flash a provisioning step firmware.
# Usage: ./flash_step.sh <step_number> [--build]   e.g. ./flash_step.sh 1 --build
#
# By default only flashes (assumes firmware was already built).
# Pass --build to build before flashing.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

# Portable serial port detection (macOS + Linux)
# shellcheck source=../../scripts/detect_serial_port.sh
. "$REPO_ROOT/scripts/detect_serial_port.sh"
detect_device_port
PORT="${DEVICE_PORT}"

SKIP_BUILD=1
STEP=""

while [ $# -gt 0 ]; do
    case "$1" in
        --build) SKIP_BUILD="" ; shift ;;
        [1-8])   STEP="$1"    ; shift ;;
        *)
            echo "Usage: $0 <step_number> [--build]"
            echo ""
            echo "Steps:"
            echo "  1  Read chip info           (read-only, safe)"
            echo "  2  Write config zone        (reversible until step 3)"
            echo "  3  Lock config zone         (IRREVERSIBLE)"
            echo "  4  Generate & write keys    (save output!)"
            echo "  5  Lock data zone           (IRREVERSIBLE)"
            echo "  6  Verify crypto operations (read-only, safe)"
            echo "  7  Write device certificate (slot 8, re-runnable)"
            echo "  8  Write OTA verify key     (slot 10, re-runnable)"
            echo ""
            echo "Example: $0 1          # flash step 1 (firmware must be pre-built)"
            echo "         $0 1 --build  # build then flash step 1"
            exit 1
            ;;
    esac
done

if [ -z "$STEP" ]; then
    echo "Error: step number required (1-8)"
    exit 1
fi
case "$STEP" in
    1) DIR="step1_read_info" ;;
    2) DIR="step2_write_config" ;;
    3) DIR="step3_lock_config" ;;
    4) DIR="step4_generate_keys" ;;
    5) DIR="step5_lock_data" ;;
    6) DIR="step6_verify" ;;
    7) DIR="step7_write_cert" ;;
    8) DIR="step8_write_ota_key" ;;
    *) echo "Error: step must be 1-8"; exit 1 ;;
esac

STEP_DIR="$SCRIPT_DIR/$DIR"
if [ ! -d "$STEP_DIR" ]; then
    echo "Error: directory $STEP_DIR not found"
    exit 1
fi

# Source ESP-IDF
if [ -z "${IDF_PATH:-}" ]; then
    for candidate in \
        "$HOME/.espressif/v5.5.3/esp-idf" \
        "$HOME/.espressif/esp-idf" \
        "$HOME/esp/esp-idf"; do
        if [ -f "$candidate/export.sh" ]; then
            . "$candidate/export.sh" 2>/dev/null
            break
        fi
    done
fi

if ! command -v idf.py &>/dev/null; then
    echo "Error: idf.py not found. Source ESP-IDF export.sh first."
    exit 1
fi

cd "$STEP_DIR"

if [ -z "$SKIP_BUILD" ]; then
    echo "=== Building $DIR ==="
    idf.py set-target esp32c6
    idf.py build
    echo ""
fi

echo "=== Flashing $DIR to $PORT ==="
idf.py -p "$PORT" flash monitor
