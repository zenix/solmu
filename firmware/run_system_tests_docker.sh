#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# run_system_tests_docker.sh — Run system tests entirely inside Docker.
#
# Usage:
#   ./run_system_tests_docker.sh --flash                 flash + run all tests (default: no rebuild)
#   ./run_system_tests_docker.sh --flash --build         rebuild firmware first, then flash + test
#   ./run_system_tests_docker.sh --test ST019            single test
#   ./run_system_tests_docker.sh --test ST001 ST005      multiple tests
#   ./run_system_tests_docker.sh --list                  list available tests
#   ./run_system_tests_docker.sh --debug                 enable debug logging
#   DEVICE_PORT=/dev/ttyACM1 ./run_system_tests_docker.sh --flash
#
# Host requirements:
#   macOS  — Docker Desktop + esptool (pip install esptool or pipx install esptool)
#             esptool is used on the host for flashing; no other host tools needed.
#   Ubuntu — Docker + user in dialout group (./install.sh -d)
#
# Architecture:
#   macOS:  firmware is flashed on the HOST (via esptool.py); a lightweight
#           flash agent (scripts/flash_agent.py) handles per-test NVS flashing
#           and serial monitoring on the host, writing logs to a volume-shared
#           directory the container can read.
#   Linux:  the serial device is bind-mounted directly into the container with
#           --device; no host agent is needed.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# ---------------------------------------------------------------------------
# Detect host environment
# ---------------------------------------------------------------------------

# shellcheck source=scripts/detect_host_ip.sh
. "$REPO_ROOT/scripts/detect_host_ip.sh"
detect_host_ip

# shellcheck source=scripts/detect_serial_port.sh
. "$REPO_ROOT/scripts/detect_serial_port.sh"

OS="$(uname)"
FLASH_AGENT_PORT="${FLASH_AGENT_PORT:-8766}"
AGENT_PID=""

# ---------------------------------------------------------------------------
# Parse wrapper-level arguments (pass remainder to run_system_tests.sh)
# ---------------------------------------------------------------------------

SKIP_BUILD=1   # default: don't rebuild; run build.sh separately or pass --build
FORWARD_ARGS=()
DEVICE_SHORTNAME="${DEVICE_SHORTNAME:-default}"

while [ $# -gt 0 ]; do
    case "$1" in
        --build) SKIP_BUILD="" ;;
        --skip-build) SKIP_BUILD=1 ;;
        --device)
            shift
            DEVICE_SHORTNAME="${1:-default}"
            FORWARD_ARGS+=(--device "$DEVICE_SHORTNAME")
            ;;
        --flash)
            # Consumed here: always flash mode inside container.
            # Accept optional explicit port after --flash.
            if [ $# -gt 1 ]; then
                case "${2:-}" in
                    /dev/tty*|/dev/cu.*|COM[0-9]*)
                        shift; DEVICE_PORT="$1"; export DEVICE_PORT ;;
                esac
            fi
            ;;
        --list)
            exec bash "$REPO_ROOT/run_system_tests.sh" --list
            ;;
        /dev/tty*|/dev/cu.*|COM[0-9]*)
            DEVICE_PORT="$1"; export DEVICE_PORT ;;
        *) FORWARD_ARGS+=("$1") ;;
    esac
    shift
done
export DEVICE_SHORTNAME

detect_device_port

# ---------------------------------------------------------------------------
# Build firmware on host (optional)
# ---------------------------------------------------------------------------

SYSTEST_DIR="$REPO_ROOT/system_test"

if [ -z "$SKIP_BUILD" ]; then
    echo "=== Building system test firmware ==="
    "$REPO_ROOT/docker-build.sh" --project-dir system_test --clean
fi

# ---------------------------------------------------------------------------
# Platform-specific serial setup
# ---------------------------------------------------------------------------

COMPOSE_FILES=(-f docker-compose.test.yml)
TMP_OVERRIDE=""
EXTRA_ENV=()

cleanup() {
    if [ -n "$AGENT_PID" ] && kill -0 "$AGENT_PID" 2>/dev/null; then
        echo "[agent] Stopping flash agent (pid $AGENT_PID)"
        kill "$AGENT_PID" 2>/dev/null || true
        wait "$AGENT_PID" 2>/dev/null || true
    fi
    docker compose "${COMPOSE_FILES[@]}" down --remove-orphans 2>/dev/null || true
    [ -n "$TMP_OVERRIDE" ] && rm -f "$TMP_OVERRIDE"
}
trap cleanup EXIT INT TERM

case "$OS" in
    Darwin)
        # macOS: Docker Desktop cannot pass USB serial into containers.
        # Flash the full firmware on the host now, then start a flash agent
        # that the container calls for per-test NVS flashing and serial monitoring.
        COMPOSE_FILES+=(-f docker-compose.test.macos.yml)

        echo "=== Flashing full firmware on host ==="
        (cd "$SYSTEST_DIR/build" && \
         esptool.py -p "$DEVICE_PORT" \
             --before default_reset --after hard_reset \
             write_flash $(cat flash_project_args))

        mkdir -p "$REPO_ROOT/.systest_tmp"
        SERIAL_LOG="$REPO_ROOT/.systest_tmp/serial.log"
        echo "=== Starting flash agent on host (port $FLASH_AGENT_PORT) ==="
        DEVICE_PORT="$DEVICE_PORT" \
        SERIAL_LOG="$SERIAL_LOG" \
        FLASH_AGENT_PORT="$FLASH_AGENT_PORT" \
            python3 "$REPO_ROOT/scripts/flash_agent.py" &
        AGENT_PID=$!

        # Wait for agent to be ready
        local_wait=0
        until curl -sf "http://localhost:${FLASH_AGENT_PORT}/health" >/dev/null 2>&1; do
            sleep 0.5
            local_wait=$(( local_wait + 1 ))
            if [ $local_wait -ge 20 ]; then
                echo "ERROR: flash agent did not start in time" >&2
                exit 1
            fi
        done

        EXTRA_ENV+=(
            -e FLASH_AGENT_PORT="$FLASH_AGENT_PORT"
            -e SKIP_INITIAL_FLASH=1
        )
        ;;
    *)
        # Linux: bind-mount the serial device directly into the container.
        TMP_OVERRIDE="$(mktemp /tmp/docker-compose-device.XXXXXX.yml)"
        cat > "$TMP_OVERRIDE" <<EOF
services:
  runner:
    devices:
      - "${DEVICE_PORT}:${DEVICE_PORT}"
EOF
        COMPOSE_FILES+=(-f "$TMP_OVERRIDE")
        ;;
esac

export HOST_IP

# ---------------------------------------------------------------------------
# Build runner image and run tests
# ---------------------------------------------------------------------------

echo "=== Building runner image ==="
docker compose "${COMPOSE_FILES[@]}" build runner

echo "=== Running system tests in container ==="
echo "  HOST_IP:     $HOST_IP"
echo "  DEVICE_PORT: $DEVICE_PORT"
[ ${#FORWARD_ARGS[@]} -gt 0 ] && echo "  Args:        ${FORWARD_ARGS[*]}"

docker compose "${COMPOSE_FILES[@]}" run --rm --service-ports \
    -e HOST_IP="$HOST_IP" \
    -e DEVICE_PORT="$DEVICE_PORT" \
    -e RUN_MODE=flash \
    "${EXTRA_ENV[@]+"${EXTRA_ENV[@]}"}" \
    runner \
    bash run_system_tests.sh --skip-build --flash \
        "${FORWARD_ARGS[@]+"${FORWARD_ARGS[@]}"}"
