#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# kill_load_tests.sh — find and kill all running load test processes.
set -euo pipefail

PATTERNS=(
    'run_load_tests\.sh'
    'tests/load/run_all_load\.sh'
    'tests/load/LT[0-9]'
    'mqtt_sender\.py'
    'mqtt_receiver\.py'
    'metrics_collector\.py'
    'mosquitto.*load'
)

COMBINED=$(IFS='|'; echo "${PATTERNS[*]}")
PIDS=$(pgrep -f "$COMBINED" 2>/dev/null | grep -v "^$$\$" || true)

if [ -z "$PIDS" ]; then
    echo "No load test processes found."
    exit 0
fi

echo "Found load test processes:"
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
