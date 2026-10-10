#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# print_device_info.sh — Read ATECC608B chip info via secure_cert_mfg.py.
# Auto-detects serial port on macOS (/dev/cu.*) and Linux (/dev/ttyACM*, /dev/ttyUSB*).
# Override port with: DEVICE_PORT=/dev/cu.usbmodem101 ./print_device_info.sh
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

# shellcheck source=../../scripts/detect_serial_port.sh
. "$REPO_ROOT/scripts/detect_serial_port.sh"
detect_device_port --required

echo "Using port: $DEVICE_PORT"
secure_cert_mfg.py --port "$DEVICE_PORT" --type --i2c-sda-pin 6 --i2c-scl-pin 7 --target_chip esp32c6
