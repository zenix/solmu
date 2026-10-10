#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# provision.sh — Build, flash, and monitor the ATECC608B provisioning firmware.
#
# Usage:
#   ./provision.sh                           # auto-detect port
#   DEVICE_PORT=/dev/ttyACM1 ./provision.sh  # explicit port

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Source ESP-IDF if not already active
if [ -z "${IDF_PATH:-}" ]; then
    for candidate in \
        "$HOME/.espressif/esp-idf" \
        "$HOME/.espressif/v5.5.3/esp-idf" \
        "$HOME/.espressif/v5.4/esp-idf" \
        "$HOME/.espressif/v5.3/esp-idf"; do
        if [ -f "$candidate/export.sh" ]; then
            echo "Sourcing ESP-IDF from $candidate"
            # shellcheck source=/dev/null
            . "$candidate/export.sh" 2>/dev/null
            break
        fi
    done
fi

if [ -z "${IDF_PATH:-}" ]; then
    echo "ERROR: IDF_PATH not set. Source ESP-IDF first." >&2
    exit 1
fi

# Auto-detect device port
if [ -z "${DEVICE_PORT:-}" ]; then
    for p in /dev/ttyACM* /dev/ttyUSB*; do
        if [ -r "$p" ]; then
            DEVICE_PORT="$p"
            break
        fi
    done
fi

if [ -z "${DEVICE_PORT:-}" ]; then
    echo "ERROR: No device found. Connect your ESP32-C6 or set DEVICE_PORT." >&2
    exit 1
fi

echo ""
echo "============================================"
echo "  ATECC608B Provisioning Tool"
echo "============================================"
echo "  Device port: $DEVICE_PORT"
echo "  ESP-IDF:     $IDF_PATH"
echo ""
echo "  WARNING: This tool will PERMANENTLY lock"
echo "  the ATECC608B secure element."
echo "============================================"
echo ""

cd "$SCRIPT_DIR"

# Build
echo "--- Building provisioning firmware ---"
idf.py set-target esp32c6
idf.py build

# Flash and monitor (interactive — user types confirmations)
echo ""
echo "--- Flashing and starting provisioning ---"
echo "--- Follow the prompts in the serial output ---"
echo ""
idf.py -p "$DEVICE_PORT" flash monitor
