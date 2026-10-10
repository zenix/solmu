#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# run_all_load.sh — Run all load tests in sequence, collect results.
#
# Usage:
#   ./run_all_load.sh             run all tests
#   ./run_all_load.sh LT009       run single test
#   ./run_all_load.sh LT001 LT020 run multiple tests
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

ALL_TESTS=(
    LT001 LT002 LT003 LT004
    LT005 LT006 LT007
    LT008 LT009 LT010 LT011
    LT012 LT013
    LT014 LT015 LT016
    LT017
    LT018 LT019
    LT020 LT021
    LT022
    LT023
    LT024 LT025
    LT026
)

PASS_COUNT=0
FAIL_COUNT=0
SKIP_COUNT=0
declare -a FAIL_LIST=()
declare -a PASS_LIST=()

COOLDOWN="${LOAD_COOLDOWN_S:-10}"

run_one() {
    local test_id="$1"
    local matched
    matched=$(ls "${SCRIPT_DIR}/${test_id}_"*.sh 2>/dev/null | head -1)
    if [ -z "$matched" ]; then
        printf "\033[0;33mWARN\033[0m No script found for %s\n" "$test_id" >&2
        return
    fi

    local start_ts
    start_ts=$(date +%s)
    printf "\n\033[0;36m>>> %s\033[0m\n" "$test_id"
    printf "    Script: %s\n" "$(basename "$matched")"

    local rc=0
    local out_file="${REPO_ROOT}/.load_results/${test_id}_output.tmp"
    bash "$matched" 2>&1 | tee "$out_file" || rc=$?
    local elapsed=$(( $(date +%s) - start_ts ))

    # Detect SKIP (test exited 0 but printed "SKIP LTxxx")
    if grep -q "^SKIP " "$out_file" 2>/dev/null; then
        SKIP_COUNT=$((SKIP_COUNT + 1))
    elif [ "$rc" -eq 0 ]; then
        PASS_COUNT=$((PASS_COUNT + 1))
        PASS_LIST+=("$test_id")
    else
        FAIL_COUNT=$((FAIL_COUNT + 1))
        FAIL_LIST+=("$test_id")
    fi
    rm -f "$out_file"

    printf "    Duration: %ds\n" "$elapsed"

    # Cooldown between tests — let device drain queues and stabilize
    if [ "$COOLDOWN" -gt 0 ]; then
        printf "    Cooldown: %ds\n" "$COOLDOWN"
        sleep "$COOLDOWN"
    fi
}

# Handle specified tests or all tests
if [ $# -ge 1 ]; then
    for tid in "$@"; do
        run_one "$tid"
    done
else
    for tid in "${ALL_TESTS[@]}"; do
        run_one "$tid"
    done
fi

# ---------------------------------------------------------------------------
# Final summary
# ---------------------------------------------------------------------------
echo ""
echo "==========================================="
printf "  Load Test Results:\n"
printf "    \033[0;32m%d PASS\033[0m" "$PASS_COUNT"
printf "  \033[0;31m%d FAIL\033[0m" "$FAIL_COUNT"
printf "  \033[0;33m%d SKIP\033[0m\n" "$SKIP_COUNT"
if [ ${#FAIL_LIST[@]} -gt 0 ]; then
    printf "    Failed: %s\n" "${FAIL_LIST[*]}"
fi
echo "==========================================="

# Generate aggregate report if we ran multiple tests
LOAD_RESULTS="${REPO_ROOT}/.load_results"
if [ -d "$LOAD_RESULTS" ] && [ ${#PASS_LIST[@]} -gt 1 ]; then
    echo ""
    echo "Generating aggregate report..."
    python3 "${SCRIPT_DIR}/tools/report_generator.py" \
        --aggregate "$LOAD_RESULTS" \
        --output "${LOAD_RESULTS}/aggregate_report.json" \
        --text-output "${LOAD_RESULTS}/aggregate_report.txt" \
        2>/dev/null || true
    python3 "${SCRIPT_DIR}/tools/html_report_generator.py" \
        --aggregate "$LOAD_RESULTS" \
        --output "${LOAD_RESULTS}/load_test_report.html" \
        2>/dev/null || true
    echo "HTML report: ${LOAD_RESULTS}/load_test_report.html"
fi

# Exit with failure if any test failed
[ "$FAIL_COUNT" -eq 0 ]
