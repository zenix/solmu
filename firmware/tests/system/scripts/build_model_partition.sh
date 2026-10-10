#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# Build tflite_model partition image for system test ST020.
# Usage: build_model_partition.sh [path_to.tflite]
#   If no arg: use tests/system/data/minimal_identity.tflite (create with gen_minimal_model.py if missing).
# Output: tests/system/data/tflite_model_<device>.bin  (e.g. tflite_model_custom1.bin)
#
# TFLITE_MODEL_PARTITION_SIZE — partition size in bytes (hex or decimal).
#   Inherited from common.sh via DEVICE_SHORTNAME; default 0x40000 (256 KB, 4 MB flash layout).
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DATA_DIR="${SCRIPT_DIR}/../data"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
PARTITION_SIZE=$(( ${TFLITE_MODEL_PARTITION_SIZE:-0x40000} ))

mkdir -p "$DATA_DIR"

if [ $# -ge 1 ]; then
    tflite_src="$1"
else
    tflite_src="${DATA_DIR}/minimal_identity.tflite"
    if [ ! -f "$tflite_src" ]; then
        echo "Minimal model not found. Generate it with:" >&2
        echo "  python3 ${SCRIPT_DIR}/gen_minimal_model.py" >&2
        exit 1
    fi
fi

if [ ! -f "$tflite_src" ]; then
    echo "Error: $tflite_src not found" >&2
    exit 1
fi

out_bin="${DATA_DIR}/tflite_model_${DEVICE_SHORTNAME:-default}.bin"
# Copy .tflite to output then pad to partition size with 0xFF
cp "$tflite_src" "$out_bin"
tflite_len=$(stat -c%s "$out_bin" 2>/dev/null || stat -f%z "$out_bin" 2>/dev/null)
if [ "$tflite_len" -lt "$PARTITION_SIZE" ]; then
    pad_len=$((PARTITION_SIZE - tflite_len))
    dd if=/dev/zero bs=1 count="$pad_len" 2>/dev/null | tr '\0' '\377' >> "$out_bin"
fi
# Ensure exact size (truncate if over; truncate may be missing on some systems)
if command -v truncate >/dev/null 2>&1; then
    truncate -s $PARTITION_SIZE "$out_bin" 2>/dev/null || true
fi

echo "$out_bin"
