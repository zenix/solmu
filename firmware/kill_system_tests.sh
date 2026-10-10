#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# kill_system_tests.sh — find and kill all running system test processes.
set -euo pipefail

PATTERNS=(
    'run_system_tests\.sh'
    'tests/system/run_all\.sh'
    'tests/system/ST[0-9]'
    'idf\.py.*monitor'
    'idf_monitor\.py'
    'esp_idf_monitor'
    'mosquitto.*systest_tmp'
    'mosquitto_sub.*systest'
    'mosquitto_pub.*systest'
)

COMBINED=$(IFS='|'; echo "${PATTERNS[*]}")
PIDS=$(pgrep -f "$COMBINED" 2>/dev/null | grep -v "^$$\$" || true)

if [ -z "$PIDS" ]; then
    echo "No system test processes found."
    exit 0
fi

echo "Found system test processes:"
ps -p "$(echo $PIDS | tr ' ' ',')" -o pid= -o args= 2>/dev/null || true
echo ""

kill $PIDS 2>/dev/null || true
sleep 1

# Force-kill any survivors
REMAINING=$(pgrep -f "$COMBINED" 2>/dev/null | grep -v "^$$\$" || true)
if [ -n "$REMAINING" ]; then
    echo "Force-killing remaining processes..."
    kill -9 $REMAINING 2>/dev/null || true
fi

echo "Done."
