#! /bin/sh

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# activate.sh — Source ESP-IDF for native (non-Docker) development.
# Only needed if you're NOT using ./build.sh (which uses Docker).
# Searches common install locations; override with IDF_PATH env var.
#
# Usage:  source ./activate.sh
#
# To install ESP-IDF v5.5.3 at the expected path:
#   git clone --depth 1 --branch v5.5.3 \
#     https://github.com/espressif/esp-idf.git \
#     "$HOME/.espressif/v5.5.3/esp-idf"
#   "$HOME/.espressif/v5.5.3/esp-idf/install.sh" esp32c6

_idf_found=0
for _candidate in \
    "$HOME/.espressif/v5.5.3/esp-idf" \
    "$HOME/.espressif/esp-idf" \
    "$HOME/.espressif/v5.4/esp-idf" \
    "$HOME/esp/esp-idf"; do
    if [ -f "$_candidate/export.sh" ]; then
        echo "Sourcing ESP-IDF from $_candidate"
        . "$_candidate/export.sh"
        _idf_found=1
        break
    fi
done

if [ "$_idf_found" -eq 0 ]; then
    echo "ERROR: ESP-IDF not found. See comments in activate.sh for install instructions." >&2
fi
unset _candidate _idf_found
