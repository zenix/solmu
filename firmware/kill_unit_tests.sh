#!/usr/bin/env bash
# kill_unit_tests.sh — find and kill all running unit test processes.
set -euo pipefail

PATTERNS=(
    'run_unit_tests\.sh'
    'idf\.py.*tests/unit'
    'idf\.py.*flash monitor'
    'idf_monitor\.py'
    'esp_idf_monitor'
)

COMBINED=$(IFS='|'; echo "${PATTERNS[*]}")
PIDS=$(pgrep -f "$COMBINED" 2>/dev/null | grep -v "^$$\$" || true)

if [ -z "$PIDS" ]; then
    echo "No unit test processes found."
    exit 0
fi

echo "Found unit test processes:"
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
