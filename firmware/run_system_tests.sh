#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# run_system_tests.sh — top-level entry point for the IoT Edge Gateway system
# test suite.
#
# Usage:
#   ./run_system_tests.sh                          build system_test firmware only
#   ./run_system_tests.sh --flash [PORT]           run all tests on real device
#   ./run_system_tests.sh --flash --test ST019     run single test on device
#   ./run_system_tests.sh --flash --test ST001 ST005 ST051   run multiple tests
#   ./run_system_tests.sh --list                   list all test IDs
#   ./run_system_tests.sh --skip-build --flash     skip build, run all tests
#   ./run_system_tests.sh --debug --flash          run with debug logging (DEBUG=1)
#   DEBUG=2 ./run_system_tests.sh --flash          run with full bash tracing
#   ./run_system_tests.sh --flash --device mydev2  use tests/system/devices/mydev2/ creds
#
# Device port is auto-detected (first /dev/ttyACM* or /dev/ttyUSB*) when
# --flash is used without an explicit port.  Override with DEVICE_PORT env var.
#
# Prerequisites:
#   mosquitto_pub, mosquitto_sub  (MQTT client tools)
#   esptool.py         (comes with ESP-IDF)
#   nvs_partition_gen.py (comes with ESP-IDF)
#   socat, curl, python3 (for ST016/ST017/ST018/ST019)
#   nc (netcat)

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=tests/common_runner.sh
. "$REPO_ROOT/tests/common_runner.sh"

SYSTEST_DIR="$REPO_ROOT/system_test"
TESTS_SYSTEM="$REPO_ROOT/tests/system"

setup_logging ".systest_tmp"

# ---------------------------------------------------------------------------
# Argument parsing
# ---------------------------------------------------------------------------

RUN_MODE=""
TESTS=()
DEVICE_PORT="${DEVICE_PORT:-}"
SKIP_BUILD=""
DEVICE_SHORTNAME="${DEVICE_SHORTNAME:-default}"

while [ $# -gt 0 ]; do
    case "$1" in
        --flash) RUN_MODE=flash ;;
        --skip-build) SKIP_BUILD=1 ;;
        --debug) export DEBUG="${DEBUG:-1}" ;;
        --device)
            shift
            DEVICE_SHORTNAME="${1:-default}"
            ;;
        --test)
            # Consume all following test IDs until next flag or device path
            while [ $# -gt 1 ]; do
                case "${2:-}" in
                    -*|/dev/*|COM*) break ;;
                    *) shift; TESTS+=("$1") ;;
                esac
            done
            ;;
        --list)
            echo "Available system tests:"
            ls "$TESTS_SYSTEM"/ST*.sh | sed 's|.*/||;s|\.sh$||' | sort
            exit 0
            ;;
        /dev/tty*|/dev/cu.*|COM[0-9]*)
            DEVICE_PORT="$1"
            ;;
        ST*)
            TESTS+=("$1")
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
# Build system test firmware
# ---------------------------------------------------------------------------

build_firmware "$SYSTEST_DIR" --fullclean

if [ -z "$RUN_MODE" ]; then
    echo ""
    if [ -z "$SKIP_BUILD" ]; then
        echo "Build complete. System test firmware:"
        echo "  ${SYSTEST_DIR}/build/iot_edge_gateway_systest.bin"
        echo ""
    fi
    echo "Run options:"
    echo "  $0 --flash [PORT]        # all tests on real device"
    echo "  $0 --flash --test ST019  # single test on device"
    echo "  $0 --list                # list test IDs"
    echo "  Add --skip-build to any run command to reuse the last firmware build"
    exit 0
fi

# ---------------------------------------------------------------------------
# Device credential directory — scaffold / auto-migrate
# ---------------------------------------------------------------------------

export DEVICE_SHORTNAME
bash "$TESTS_SYSTEM/scripts/init_device.sh" "$DEVICE_SHORTNAME" 2>&1 | grep -v "^\[OK\]" | grep -v "^Run tests" || true

# ---------------------------------------------------------------------------
# Flash
# ---------------------------------------------------------------------------

detect_device_port
echo "Device: $DEVICE_PORT"
# SKIP_INITIAL_FLASH=1 is set by the Docker wrappers, which perform the initial
# full firmware flash on the host before starting the container.
if [ -z "${SKIP_INITIAL_FLASH:-}" ]; then
    flash_firmware "$SYSTEST_DIR" "$DEVICE_PORT"
fi

# ---------------------------------------------------------------------------
# Export environment for test scripts
# ---------------------------------------------------------------------------

export RUN_MODE
export DEVICE_PORT
export DEVICE_SHORTNAME
export DEBUG="${DEBUG:-0}"
export MQTT_PORT="${MQTT_PORT:-1883}"
export HTTP_SERVER_PORT="${HTTP_SERVER_PORT:-8080}"
export TCP_LISTENER_PORT="${TCP_LISTENER_PORT:-9001}"

# ---------------------------------------------------------------------------
# Run tests
# ---------------------------------------------------------------------------

echo ""
echo "=== System tests (mode=$RUN_MODE) ==="
if [ "${DEBUG:-0}" != "0" ]; then
    echo "[DBG ] DEBUG=$DEBUG"
    echo "[DBG ] RUN_MODE=$RUN_MODE"
    echo "[DBG ] MQTT_PORT=$MQTT_PORT"
    echo "[DBG ] SYSTEST_BUILD=${SYSTEST_BUILD:-${SYSTEST_DIR}/build}"
    echo "[DBG ] HTTP_SERVER_PORT=$HTTP_SERVER_PORT"
    echo "[DBG ] TCP_LISTENER_PORT=$TCP_LISTENER_PORT"
    [ ${#TESTS[@]} -gt 0 ] && echo "[DBG ] TESTS=${TESTS[*]}"
    [ -n "$DEVICE_PORT" ] && echo "[DBG ] DEVICE_PORT=$DEVICE_PORT"
fi

TEST_RC=0
if [ ${#TESTS[@]} -gt 0 ]; then
    bash "$TESTS_SYSTEM/run_all.sh" "${TESTS[@]}" || TEST_RC=$?
else
    bash "$TESTS_SYSTEM/run_all.sh" || TEST_RC=$?
fi

# Print HTML report path if generated
REPORT_HTML="${REPO_ROOT}/.systest_tmp/system_test_report.html"
if [ -f "$REPORT_HTML" ]; then
    echo ""
    echo "HTML report: $REPORT_HTML"
fi

exit "$TEST_RC"
