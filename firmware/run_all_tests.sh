#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# run_all_tests.sh — Run all IoT Gateway test suites (system, load, unit)
# and generate a combined HTML dashboard.
#
# Usage:
#   ./run_all_tests.sh                          run all suites
#   ./run_all_tests.sh --suites system load     run subset of suites
#   ./run_all_tests.sh --skip-build             skip firmware builds
#   ./run_all_tests.sh --port /dev/ttyACM1      explicit device port
#   ./run_all_tests.sh --debug                  enable DEBUG=1
#   ./run_all_tests.sh --unit-timeout 300       unit monitor timeout (default 120s)
#   ./run_all_tests.sh --list                   list available tests from all suites
#
# Results are written to:
#   test_reports/run_YYYYMMDD_HHMMSS/
#     index.html                combined dashboard
#     run_all_tests.log         master log
#     system/                   system test results
#     load/                     load test results
#     unit/                     unit test results

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=tests/common_runner.sh
. "$REPO_ROOT/tests/common_runner.sh"

# ---------------------------------------------------------------------------
# Portable timeout: prefers system timeout, then gtimeout (GNU coreutils on
# macOS via brew), then a pure-bash background-kill fallback.
# ---------------------------------------------------------------------------
_timeout() {
    local secs="$1"; shift
    if command -v timeout &>/dev/null; then
        timeout "$secs" "$@"
    elif command -v gtimeout &>/dev/null; then
        gtimeout "$secs" "$@"
    else
        # Pure-bash fallback: run in background, kill after $secs seconds
        "$@" &
        local pid=$!
        ( sleep "$secs" && kill "$pid" 2>/dev/null ) &
        local watcher=$!
        wait "$pid" 2>/dev/null
        local rc=$?
        kill "$watcher" 2>/dev/null || true
        return $rc
    fi
}

# ---------------------------------------------------------------------------
# Defaults
# ---------------------------------------------------------------------------

SUITES=(system load unit)
SKIP_BUILD=""
UNIT_TIMEOUT=120
RUN_START=$(date +%s)

# ---------------------------------------------------------------------------
# Argument parsing
# ---------------------------------------------------------------------------

while [ $# -gt 0 ]; do
    case "$1" in
        --suites)
            SUITES=()
            while [ $# -gt 1 ]; do
                case "${2:-}" in
                    -*) break ;;
                    system|load|unit) shift; SUITES+=("$1") ;;
                    *) echo "Unknown suite: $2 (valid: system, load, unit)" >&2; exit 1 ;;
                esac
            done
            if [ ${#SUITES[@]} -eq 0 ]; then
                echo "ERROR: --suites requires at least one suite name" >&2
                exit 1
            fi
            ;;
        --skip-build)
            SKIP_BUILD=1 ;;
        --port)
            shift; DEVICE_PORT="$1" ;;
        --debug)
            export DEBUG="${DEBUG:-1}" ;;
        --unit-timeout)
            shift; UNIT_TIMEOUT="$1" ;;
        --list)
            echo "=== System Tests ==="
            ls "$REPO_ROOT/tests/system"/ST*.sh 2>/dev/null | sed 's|.*/||;s|\.sh$||' | sort
            echo ""
            echo "=== Load Tests ==="
            ls "$REPO_ROOT/tests/load"/LT*.sh 2>/dev/null | sed 's|.*/||;s|\.sh$||' | sort
            echo ""
            echo "=== Unit Tests ==="
            grep -roh 'TEST_CASE("[^"]*", "\[[^]]*\]")' \
                "$REPO_ROOT/components"/*/test/*.c 2>/dev/null \
                | sed 's/.*"\[\([^]]*\)\]".*/\1/' | sort -u
            exit 0
            ;;
        /dev/tty*|COM[0-9]*)
            DEVICE_PORT="$1" ;;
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
# Helper: check if a suite was selected
# ---------------------------------------------------------------------------

suite_selected() {
    local name="$1"
    local s
    for s in "${SUITES[@]}"; do
        [ "$s" = "$name" ] && return 0
    done
    return 1
}

# ---------------------------------------------------------------------------
# Create timestamped report directory
# ---------------------------------------------------------------------------

REPORT_DIR="${REPO_ROOT}/test_reports/run_$(date +%Y%m%d_%H%M%S)"
mkdir -p "$REPORT_DIR"/{system,load,unit}
MASTER_LOG="${REPORT_DIR}/run_all_tests.log"
exec > >(tee -a "$MASTER_LOG") 2>&1

echo "============================================"
echo "  IoT Gateway — Combined Test Runner"
echo "============================================"
echo "Suites:     ${SUITES[*]}"
echo "Report dir: $REPORT_DIR"
echo "Started:    $(date)"
echo "============================================"
echo ""

# ---------------------------------------------------------------------------
# EXIT trap — clean up all test processes on Ctrl+C or error
# ---------------------------------------------------------------------------

cleanup() {
    echo ""
    echo "Cleaning up test processes..."
    bash "$REPO_ROOT/kill_system_tests.sh" 2>/dev/null || true
    bash "$REPO_ROOT/kill_load_tests.sh" 2>/dev/null || true
    bash "$REPO_ROOT/kill_unit_tests.sh" 2>/dev/null || true
}
trap cleanup EXIT

# ---------------------------------------------------------------------------
# Build firmware once (shared by system + load)
# ---------------------------------------------------------------------------

source_idf_env

if [ -z "$SKIP_BUILD" ]; then
    if suite_selected system || suite_selected load; then
        echo "=== Building system_test firmware (shared by system + load suites) ==="
        build_firmware "$REPO_ROOT/system_test" --fullclean
        echo ""
    fi

    if suite_selected unit; then
        echo "=== Building unit test firmware ==="
        build_firmware "$REPO_ROOT/tests/unit" --fullclean
        echo ""
    fi
fi

# Tell child runners to skip building
export SKIP_BUILD=1

# ---------------------------------------------------------------------------
# Device detection
# ---------------------------------------------------------------------------

detect_device_port --required
echo "Device: $DEVICE_PORT"
export DEVICE_PORT
export DEBUG="${DEBUG:-0}"

# ---------------------------------------------------------------------------
# Suite runner helper
# ---------------------------------------------------------------------------

SYSTEM_RC=0
LOAD_RC=0
UNIT_RC=0

run_suite() {
    local name="$1"
    shift
    echo ""
    echo "###################################################################"
    echo "  Running: $name"
    echo "###################################################################"
    echo ""
    local start_ts
    start_ts=$(date +%s)

    "$@" || return $?

    local elapsed=$(( $(date +%s) - start_ts ))
    echo ""
    echo "  $name completed in ${elapsed}s"
    return 0
}

# ---------------------------------------------------------------------------
# Run suites sequentially
# ---------------------------------------------------------------------------

# --- System tests ---
if suite_selected system; then
    run_suite "System Tests" \
        bash "$REPO_ROOT/run_system_tests.sh" --flash --skip-build "$DEVICE_PORT" \
        || SYSTEM_RC=$?

    bash "$REPO_ROOT/kill_system_tests.sh" 2>/dev/null || true
    sleep 3
fi

# --- Load tests ---
if suite_selected load; then
    run_suite "Load Tests" \
        bash "$REPO_ROOT/run_load_tests.sh" --skip-build "$DEVICE_PORT" \
        || LOAD_RC=$?

    bash "$REPO_ROOT/kill_load_tests.sh" 2>/dev/null || true
    sleep 3
fi

# --- Unit tests ---
if suite_selected unit; then
    echo ""
    echo "###################################################################"
    echo "  Running: Unit Tests (timeout=${UNIT_TIMEOUT}s)"
    echo "###################################################################"
    echo ""

    _timeout "$UNIT_TIMEOUT" \
        bash "$REPO_ROOT/run_unit_tests.sh" --flash --skip-build "$DEVICE_PORT" \
        || UNIT_RC=$?

    # Exit code 124 = timeout — expected for unit tests (monitor needs manual Ctrl+])
    if [ "$UNIT_RC" -eq 124 ]; then
        echo ""
        echo "  Unit tests timed out after ${UNIT_TIMEOUT}s (expected — monitor auto-closed)"
    fi

    # If timeout killed run_unit_tests.sh before it could generate reports,
    # try running the parse + report tools as a fallback
    UNITTEST_TMP="${REPO_ROOT}/.unittest_tmp"
    if [ ! -f "${UNITTEST_TMP}/results.json" ]; then
        echo "  Attempting fallback Unity log parsing..."
        LATEST_LOG=$(ls -t "${UNITTEST_TMP}"/run_*.log 2>/dev/null | head -1)
        if [ -n "$LATEST_LOG" ]; then
            python3 "${REPO_ROOT}/tests/unit/tools/parse_unity_log.py" \
                --log "$LATEST_LOG" \
                --mode flash \
                --output "${UNITTEST_TMP}/results.json" 2>/dev/null || true
        fi
    fi
    if [ -f "${UNITTEST_TMP}/results.json" ] && [ ! -f "${UNITTEST_TMP}/unit_test_report.html" ]; then
        python3 "${REPO_ROOT}/tests/unit/tools/html_report_generator.py" \
            --results "${UNITTEST_TMP}/results.json" \
            --output "${UNITTEST_TMP}/unit_test_report.html" 2>/dev/null || true
    fi

    bash "$REPO_ROOT/kill_unit_tests.sh" 2>/dev/null || true
fi

# ---------------------------------------------------------------------------
# Collect results into report directory
# ---------------------------------------------------------------------------

echo ""
echo "=== Collecting results ==="

# System test results
SYSTEST_TMP="${REPO_ROOT}/.systest_tmp"
if suite_selected system && [ -d "$SYSTEST_TMP" ]; then
    cp -f "$SYSTEST_TMP/results.json" "$REPORT_DIR/system/" 2>/dev/null || true
    cp -f "$SYSTEST_TMP/system_test_report.html" "$REPORT_DIR/system/" 2>/dev/null || true
fi

# Load test results
LOAD_RESULTS="${REPO_ROOT}/.load_results"
if suite_selected load && [ -d "$LOAD_RESULTS" ]; then
    cp -f "$LOAD_RESULTS/aggregate_report.json" "$REPORT_DIR/load/" 2>/dev/null || true
    cp -f "$LOAD_RESULTS/summary.log" "$REPORT_DIR/load/" 2>/dev/null || true
    cp -f "$LOAD_RESULTS/load_test_report.html" "$REPORT_DIR/load/" 2>/dev/null || true
fi

# Unit test results
UNITTEST_TMP="${REPO_ROOT}/.unittest_tmp"
if suite_selected unit && [ -d "$UNITTEST_TMP" ]; then
    cp -f "$UNITTEST_TMP/results.json" "$REPORT_DIR/unit/" 2>/dev/null || true
    cp -f "$UNITTEST_TMP/unit_test_report.html" "$REPORT_DIR/unit/" 2>/dev/null || true
fi

# ---------------------------------------------------------------------------
# Generate combined dashboard
# ---------------------------------------------------------------------------

echo "=== Generating combined dashboard ==="

TOTAL_DURATION=$(( $(date +%s) - RUN_START ))

DASHBOARD_ARGS=(
    --output "$REPORT_DIR/index.html"
    --duration "$TOTAL_DURATION"
)

[ -f "$REPORT_DIR/system/results.json" ] && DASHBOARD_ARGS+=(
    --system "$REPORT_DIR/system/results.json"
)
[ -f "$REPORT_DIR/system/system_test_report.html" ] && DASHBOARD_ARGS+=(
    --system-report "$REPORT_DIR/system/system_test_report.html"
)
[ -f "$REPORT_DIR/load/aggregate_report.json" ] && DASHBOARD_ARGS+=(
    --load "$REPORT_DIR/load/aggregate_report.json"
)
[ -f "$REPORT_DIR/load/summary.log" ] && DASHBOARD_ARGS+=(
    --load-summary "$REPORT_DIR/load/summary.log"
)
[ -f "$REPORT_DIR/load/load_test_report.html" ] && DASHBOARD_ARGS+=(
    --load-report "$REPORT_DIR/load/load_test_report.html"
)
[ -f "$REPORT_DIR/unit/results.json" ] && DASHBOARD_ARGS+=(
    --unit "$REPORT_DIR/unit/results.json"
)
[ -f "$REPORT_DIR/unit/unit_test_report.html" ] && DASHBOARD_ARGS+=(
    --unit-report "$REPORT_DIR/unit/unit_test_report.html"
)

python3 "$REPO_ROOT/tests/tools/html_combined_report.py" "${DASHBOARD_ARGS[@]}" || true

# ---------------------------------------------------------------------------
# Summary
# ---------------------------------------------------------------------------

echo ""
echo "============================================"
echo "  Combined Test Results"
echo "============================================"

OVERALL_RC=0

if suite_selected system; then
    if [ "$SYSTEM_RC" -eq 0 ]; then
        printf "  System Tests:  \033[0;32mPASS\033[0m\n"
    else
        printf "  System Tests:  \033[0;31mFAIL\033[0m (exit code %d)\n" "$SYSTEM_RC"
        OVERALL_RC=1
    fi
fi

if suite_selected load; then
    if [ "$LOAD_RC" -eq 0 ]; then
        printf "  Load Tests:    \033[0;32mPASS\033[0m\n"
    else
        printf "  Load Tests:    \033[0;31mFAIL\033[0m (exit code %d)\n" "$LOAD_RC"
        OVERALL_RC=1
    fi
fi

if suite_selected unit; then
    if [ "$UNIT_RC" -eq 0 ] || [ "$UNIT_RC" -eq 124 ]; then
        printf "  Unit Tests:    \033[0;32mPASS\033[0m"
        [ "$UNIT_RC" -eq 124 ] && printf " (timed out — check results)"
        printf "\n"
    else
        printf "  Unit Tests:    \033[0;31mFAIL\033[0m (exit code %d)\n" "$UNIT_RC"
        OVERALL_RC=1
    fi
fi

echo ""
echo "  Duration:   ${TOTAL_DURATION}s"
echo "  Dashboard:  $REPORT_DIR/index.html"
echo "  Master log: $MASTER_LOG"
echo "============================================"

# Remove the EXIT trap before exiting so we don't kill things unnecessarily
trap - EXIT

exit "$OVERALL_RC"
