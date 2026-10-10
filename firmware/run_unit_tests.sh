#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# run_unit_tests.sh — build and run Unity unit tests for the IoT Edge Gateway.
#
# Usage:
#   ./run_unit_tests.sh                          build only
#   ./run_unit_tests.sh --flash [PORT]           build + flash & monitor
#   ./run_unit_tests.sh --skip-build --flash     skip build, flash & monitor
#   ./run_unit_tests.sh --list                   list all test tags
#   ./run_unit_tests.sh --debug --flash          run with debug logging

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=tests/common_runner.sh
. "$REPO_ROOT/tests/common_runner.sh"

UNITTEST_TMP="${REPO_ROOT}/.unittest_tmp"

setup_logging ".unittest_tmp"

# ---------------------------------------------------------------------------
# Argument parsing
# ---------------------------------------------------------------------------

RUN_MODE=""
DEVICE_PORT=""
SKIP_BUILD=""

while [ $# -gt 0 ]; do
    case "$1" in
        --flash) RUN_MODE=flash ;;
        --skip-build) SKIP_BUILD=1 ;;
        --debug) export DEBUG="${DEBUG:-1}" ;;
        --list)
            echo "Available unit test tags:"
            grep -roh 'TEST_CASE("[^"]*", "\[[^]]*\]")' \
                "$REPO_ROOT/components"/*/test/*.c 2>/dev/null \
                | sed 's/.*"\[\([^]]*\)\]".*/\1/' | sort -u
            exit 0
            ;;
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

build_firmware "$REPO_ROOT/tests/unit" --fullclean

# ---------------------------------------------------------------------------
# Run
# ---------------------------------------------------------------------------

case "$RUN_MODE" in
    flash)
        detect_device_port
        echo "Device: $DEVICE_PORT"
        flash_firmware "$REPO_ROOT/tests/unit" "$DEVICE_PORT"
        flash_wifi_nvs "$DEVICE_PORT"
        echo "=== Opening serial monitor (Ctrl+C to exit — Unity output will appear) ==="
        if command -v idf.py &>/dev/null && [ -n "${IDF_PATH:-}" ]; then
            cd "$REPO_ROOT/tests/unit" && idf.py -p "$DEVICE_PORT" monitor
        else
            python3 -m serial.tools.miniterm --eol CR "$DEVICE_PORT" 115200
        fi
        ;;
    *)
        echo ""
        echo "Build complete. Test firmware: $REPO_ROOT/tests/unit/build/iot_edge_gateway_test.elf"
        echo ""
        echo "Run options:"
        echo "  $0 --flash [PORT]     flash and monitor (auto-detects port)"
        echo "  $0 --list             list all test tags"
        echo "  Add --skip-build to any run command to reuse the last build"
        ;;
esac

# ---------------------------------------------------------------------------
# Parse Unity output and generate HTML report
# ---------------------------------------------------------------------------
if [ -n "$RUN_MODE" ] && [ -f "$RUNNER_LOG" ]; then
    RESULTS_JSON="${UNITTEST_TMP}/results.json"
    if python3 "${REPO_ROOT}/tests/unit/tools/parse_unity_log.py" \
           --log "$RUNNER_LOG" \
           --mode "$RUN_MODE" \
           --output "$RESULTS_JSON" 2>/dev/null; then
        REPORT_HTML="${UNITTEST_TMP}/unit_test_report.html"
        if python3 "${REPO_ROOT}/tests/unit/tools/html_report_generator.py" \
               --results "$RESULTS_JSON" \
               --output "$REPORT_HTML" 2>/dev/null; then
            echo ""
            echo "HTML report: $REPORT_HTML"
        fi
    fi
fi
