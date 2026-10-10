#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# run_all.sh — iterates every ST0XX test script and collects pass/fail/skip counts.
# Called by run_system_tests.sh; can also be run directly after exporting RUN_MODE.
#
# Usage (from repo root):
#   RUN_MODE=flash  DEVICE_PORT=/dev/ttyUSB0 tests/system/run_all.sh
#   RUN_MODE=flash  tests/system/run_all.sh ST005          # single test
#   RUN_MODE=flash  tests/system/run_all.sh ST001 ST005    # multiple tests
#   RUN_MODE=flash  tests/system/run_all.sh --device mydev ST005
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

RUN_MODE="${RUN_MODE:-flash}"

# Parse --device flag before forwarding remaining args to run_one.
# Also inherit DEVICE_SHORTNAME from env (set by run_system_tests.sh).
DEVICE_SHORTNAME="${DEVICE_SHORTNAME:-default}"
_REMAINING_ARGS=()
while [ $# -gt 0 ]; do
    case "$1" in
        --device)
            shift
            DEVICE_SHORTNAME="${1:-default}"
            ;;
        *) _REMAINING_ARGS+=("$1") ;;
    esac
    shift
done
export DEVICE_SHORTNAME
set -- "${_REMAINING_ARGS[@]+"${_REMAINING_ARGS[@]}"}"

_RED='\033[0;31m'
_GRN='\033[0;32m'
_YLW='\033[0;33m'
_CYN='\033[0;36m'
_RST='\033[0m'

PASS_COUNT=0
FAIL_COUNT=0
SKIP_COUNT=0
declare -a FAIL_LIST=()

# Structured results for HTML report generation
SYSTEST_TMP="$(cd "$SCRIPT_DIR/../.." && pwd)/.systest_tmp"
mkdir -p "$SYSTEST_TMP"
RESULTS_JSONL="${SYSTEST_TMP}/results.jsonl"
: > "$RESULTS_JSONL"
RUN_START_TS=$(date +%s)

_dbg() { [ "${DEBUG:-0}" != "0" ] && printf "[DBG ] %s\n" "$*" || true; }

run_one() {
    local test_id="$1"
    # Expand glob to find the matching script for this test ID.
    local matched
    matched=$(ls "${SCRIPT_DIR}/${test_id}_"*.sh 2>/dev/null | head -1)
    if [ -z "$matched" ]; then
        printf "${_YLW}WARN${_RST} No script found for test ID: %s\n" "$test_id"
        return
    fi

    _dbg "run_one: starting $test_id ($matched) mode=$RUN_MODE"
    local start_ts
    start_ts=$(date +%s)
    printf "${_CYN}>>> Running %s${_RST}\n" "$test_id"
    local rc=0
    local out
    if [ "${DEBUG:-0}" != "0" ]; then
        # Debug mode: stream output in real-time via tee so you can watch
        # progress, while still capturing it to detect SKIP lines.
        local tmp_out="${TMPDIR:-/tmp}/systest_${test_id}_$$.log"
        bash "$matched" 2>&1 | tee "$tmp_out" || rc=$?
        out=$(cat "$tmp_out")
        rm -f "$tmp_out"
    else
        # Normal mode: capture output so we can detect SKIP lines.
        out=$(bash "$matched" 2>&1) || rc=$?
        echo "$out"
    fi
    local elapsed=$(( $(date +%s) - start_ts ))

    # Strip ANSI codes for pattern matching and reason extraction
    local clean_out status reason
    clean_out=$(echo "$out" | sed 's/\x1b\[[0-9;]*m//g')

    if echo "$clean_out" | grep -q "^SKIP "; then
        status="SKIP"
        SKIP_COUNT=$((SKIP_COUNT + 1))
        reason=$(echo "$clean_out" | grep "^SKIP " | head -1 | sed 's/^SKIP [^ ]* *[—–-] *//')
        _dbg "run_one: $test_id → SKIP (${elapsed}s)"
    elif [ "$rc" -eq 0 ]; then
        status="PASS"
        PASS_COUNT=$((PASS_COUNT + 1))
        reason=""
        _dbg "run_one: $test_id → PASS (${elapsed}s)"
    else
        status="FAIL"
        FAIL_COUNT=$((FAIL_COUNT + 1))
        FAIL_LIST+=("$test_id")
        reason=$(echo "$clean_out" | grep "^FAIL " | head -1 | sed 's/^FAIL [^ ]* *[—–-] *//')
        _dbg "run_one: $test_id → FAIL rc=$rc (${elapsed}s)"
    fi

    # Write structured result to JSONL for report generation
    local json_reason="null"
    if [ -n "$reason" ]; then
        json_reason="\"$(echo "$reason" | sed 's/\\/\\\\/g; s/"/\\"/g; s/\t/\\t/g')\""
    fi
    printf '{"test_id":"%s","status":"%s","duration_s":%d,"reason":%s}\n' \
        "$test_id" "$status" "$elapsed" "$json_reason" >> "$RESULTS_JSONL"
}

# All test IDs in order
ALL_TESTS=(
    ST001
    ST002
    ST003
    ST004
    ST005
    ST006
    ST007
    ST008
    ST009
    ST010
    ST011
    ST012
    ST013
    ST014
    ST015
    ST016
    ST017
    ST018
    ST019
    ST020
    ST021
    ST022
    ST023
    ST024
    ST025
    ST026
    ST027
    ST028
    ST029
    ST030
    ST031
    ST032
    ST033
    ST034
    ST035
    ST036
    ST037
    ST038
    ST039
    ST040
    ST041
    ST042
    ST043
    ST044
    ST045
    ST046
    ST047
    ST048
    ST049
    ST050
    ST051
    ST052
    ST053
    ST054
    ST055
    ST056
    ST057
    ST058
    ST059
    ST060
    ST061
    ST062
    ST063
    ST064
    ST065
    ST066
    ST067
    ST068
    ST069
    ST070
    ST071
    ST072
    ST073
    ST074
    ST075
    ST076
    ST077
    ST078
    ST079
    ST080
    ST081
    ST082
)

# If specific tests were passed as arguments, run only those.
if [ $# -ge 1 ]; then
    for tid in "$@"; do
        run_one "$tid"
        sleep "${INTER_TEST_SLEEP:-5}"
    done
else
    for tid in "${ALL_TESTS[@]}"; do
        run_one "$tid"
        # Pause between tests so that teardown completes before the next test
        # starts its own infrastructure.  5 s is enough even under light load;
        # increase INTER_TEST_SLEEP if you see port-in-use errors.
        sleep "${INTER_TEST_SLEEP:-5}"
    done
fi

echo ""
echo "==========================================="
printf "  Results: ${_GRN}%d PASS${_RST}  ${_RED}%d FAIL${_RST}  ${_YLW}%d SKIP${_RST}\n" \
       "$PASS_COUNT" "$FAIL_COUNT" "$SKIP_COUNT"
if [ ${#FAIL_LIST[@]} -gt 0 ]; then
    printf "  Failed:  %s\n" "${FAIL_LIST[*]}"
fi
echo "==========================================="

# ---------------------------------------------------------------------------
# Write structured results.json for HTML report generation
# ---------------------------------------------------------------------------
RUN_END_TS=$(date +%s)
RUN_DURATION=$((RUN_END_TS - RUN_START_TS))
RESULTS_JSON="${SYSTEST_TMP}/results.json"

{
    printf '{\n'
    printf '  "run_mode": "%s",\n' "$RUN_MODE"
    printf '  "timestamp": "%s",\n' "$(date -u +%Y-%m-%dT%H:%M:%S)"
    printf '  "duration_s": %d,\n' "$RUN_DURATION"
    printf '  "tests": [\n'

    first=true
    while IFS= read -r line; do
        if [ "$first" = true ]; then
            first=false
        else
            printf ',\n'
        fi
        printf '    %s' "$line"
    done < "$RESULTS_JSONL"

    printf '\n  ],\n'
    printf '  "summary": {"pass": %d, "fail": %d, "skip": %d, "total": %d}\n' \
        "$PASS_COUNT" "$FAIL_COUNT" "$SKIP_COUNT" \
        "$((PASS_COUNT + FAIL_COUNT + SKIP_COUNT))"
    printf '}\n'
} > "$RESULTS_JSON"
rm -f "$RESULTS_JSONL"

echo "Results JSON: $RESULTS_JSON"

# Generate HTML report
if python3 "${SCRIPT_DIR}/tools/html_report_generator.py" \
       --results "$RESULTS_JSON" \
       --output "${SYSTEST_TMP}/system_test_report.html" 2>/dev/null; then
    echo "HTML report:  ${SYSTEST_TMP}/system_test_report.html"
fi

[ "$FAIL_COUNT" -eq 0 ]
