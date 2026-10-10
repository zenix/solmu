#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# run_load_tests.sh — Run load/performance tests on a real ESP32 device.
#
# Usage:
#   ./run_load_tests.sh                          auto-detect port, run all tests
#   ./run_load_tests.sh --test LT009             run single test
#   ./run_load_tests.sh --test LT001 LT020       run multiple tests
#   ./run_load_tests.sh --flash /dev/ttyACM0     explicit port
#   ./run_load_tests.sh --rate 20                override message rate (msg/s)
#   ./run_load_tests.sh --duration 120           override test duration (seconds)
#   ./run_load_tests.sh --skip-build             skip firmware build
#   ./run_load_tests.sh --list                   list available tests
#
# Device port is auto-detected (first /dev/ttyACM* or /dev/ttyUSB*).
# Override with:  DEVICE_PORT=/dev/ttyACM1 ./run_load_tests.sh

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=tests/common_runner.sh
. "$REPO_ROOT/tests/common_runner.sh"

LOAD_TESTS_DIR="${REPO_ROOT}/tests/load"
SYSTEST_DIR="${REPO_ROOT}/system_test"

# -------------------------------------------------------------------------
# Parse arguments
# -------------------------------------------------------------------------

TESTS=()
SKIP_BUILD=""
DEVICE_SHORTNAME="${DEVICE_SHORTNAME:-default}"

while [ $# -gt 0 ]; do
    case "$1" in
        --device)
            shift
            DEVICE_SHORTNAME="${1:-default}"
            ;;
        --test)
            # Consume all following test IDs until next flag
            while [ $# -gt 1 ]; do
                case "${2:-}" in
                    -*|/dev/*|COM*) break ;;
                    *) shift; TESTS+=("$1") ;;
                esac
            done
            ;;
        --flash)
            # Optional port argument: --flash /dev/ttyACM0
            if [ $# -gt 1 ]; then
                case "${2:-}" in
                    /dev/*|COM*) shift; DEVICE_PORT="$1" ;;
                esac
            fi
            ;;
        --rate)
            shift; export LOAD_RATE_MSG_S="$1" ;;
        --duration)
            shift; export LOAD_DURATION_S="$1" ;;
        --warmup)
            shift; export LOAD_WARMUP_S="$1" ;;
        --skip-build)
            SKIP_BUILD=1 ;;
        --debug)
            export DEBUG=1 ;;
        --list)
            echo "Available load tests:"
            ls "${LOAD_TESTS_DIR}"/LT*.sh 2>/dev/null | sed 's|.*/||;s|\.sh$||' | sort
            exit 0
            ;;
        /dev/tty*|/dev/cu.*|COM[0-9]*)
            DEVICE_PORT="$1" ;;
        LT*)
            TESTS+=("$1") ;;
        -h|--help)
            sed -n '2,/^$/s/^# \{0,2\}//p' "$0"
            exit 0
            ;;
        *)
            echo "Unknown argument: $1" >&2
            echo "Usage: $0 [--test LT001 LT020 ...] [--flash PORT] [--rate N] [--duration N]" >&2
            exit 1
            ;;
    esac
    shift
done

# -------------------------------------------------------------------------
# Device, build, flash
# -------------------------------------------------------------------------

detect_device_port --required

export DEVICE_SHORTNAME
bash "$REPO_ROOT/tests/system/scripts/init_device.sh" "$DEVICE_SHORTNAME" 2>&1 | grep -v "^\[OK\]" | grep -v "^Run tests" || true

echo "============================================"
echo "  IoT Gateway Load Tests"
echo "============================================"
echo "Device:     $DEVICE_PORT"
echo "Rate:       ${LOAD_RATE_MSG_S:-10} msg/s"
echo "Duration:   ${LOAD_DURATION_S:-60}s"
echo "Warmup:     ${LOAD_WARMUP_S:-5}s"
[ ${#TESTS[@]} -gt 0 ] && echo "Tests:      ${TESTS[*]}"
echo "============================================"

build_firmware "$SYSTEST_DIR"
if [ -z "${SKIP_INITIAL_FLASH:-}" ]; then
    flash_firmware "$SYSTEST_DIR" "$DEVICE_PORT"
fi

# -------------------------------------------------------------------------
# Export environment for test scripts
# -------------------------------------------------------------------------

export RUN_MODE=flash
export DEVICE_PORT
export MQTT_PORT="${MQTT_PORT:-1883}"
export DEBUG="${DEBUG:-0}"

# -------------------------------------------------------------------------
# Logging (after flash so build output isn't in load test log)
# -------------------------------------------------------------------------

setup_logging ".load_results"

# -------------------------------------------------------------------------
# Run tests
# -------------------------------------------------------------------------

if [ ${#TESTS[@]} -gt 0 ]; then
    exec bash "${LOAD_TESTS_DIR}/run_all_load.sh" "${TESTS[@]}"
else
    exec bash "${LOAD_TESTS_DIR}/run_all_load.sh"
fi
