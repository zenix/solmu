#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# run_provision_docker.sh — Run ATECC608B provisioning steps in Docker.
#
# Usage:
#   ./run_provision_docker.sh <step>                          # flash + monitor step N (1-7)
#   ./run_provision_docker.sh <step> --build                  # build firmware first, then flash
#   ./run_provision_docker.sh generate-cert [options]         # generate device certificate
#   ./run_provision_docker.sh print-info                      # read chip info
#   DEVICE_PORT=/dev/ttyACM1 ./run_provision_docker.sh <step>
#
# Steps:
#   1  Read chip info           (read-only, safe)
#   2  Write config zone        (reversible until step 3)
#   3  Lock config zone         (IRREVERSIBLE)
#   4  Generate & write keys    (save output!)
#   5  Lock data zone           (IRREVERSIBLE)
#   6  Verify crypto operations (read-only, safe)
#   7  Write device certificate (slot 8, re-runnable)
#
# Host requirements:
#   macOS  — Docker Desktop + esptool (pip install esptool or pipx install esptool)
#             Firmware is built inside Docker; flashing and monitoring run on the host
#             via esptool.py and python -m serial.tools.miniterm (both ship with esptool).
#   Ubuntu — Docker + user in dialout group (run: sudo usermod -aG dialout $USER)
#             Everything runs inside the container with the serial device bind-mounted.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# shellcheck source=scripts/detect_serial_port.sh
. "$REPO_ROOT/scripts/detect_serial_port.sh"

# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

step_to_dir() {
    case "$1" in
        1) echo "step1_read_info" ;;
        2) echo "step2_write_config" ;;
        3) echo "step3_lock_config" ;;
        4) echo "step4_generate_keys" ;;
        5) echo "step5_lock_data" ;;
        6) echo "step6_verify" ;;
        7) echo "step7_write_cert" ;;
        *) echo ""; return 1 ;;
    esac
}

# ---------------------------------------------------------------------------
# Parse arguments
# ---------------------------------------------------------------------------

BUILD_FLAG=""
POSITIONAL=()

while [ $# -gt 0 ]; do
    case "$1" in
        --build) BUILD_FLAG="--build" ; shift ;;
        *)       POSITIONAL+=("$1")   ; shift ;;
    esac
done
set -- "${POSITIONAL[@]+"${POSITIONAL[@]}"}"

if [ $# -lt 1 ]; then
    cat <<EOF
Usage: $0 <step|command> [--build] [options]

Steps:
  1  Read chip info           (read-only, safe)
  2  Write config zone        (reversible until step 3)
  3  Lock config zone         (IRREVERSIBLE)
  4  Generate & write keys    (save output!)
  5  Lock data zone           (IRREVERSIBLE)
  6  Verify crypto operations (read-only, safe)
  7  Write device certificate (slot 8, re-runnable)

Flags:
  --build   Build the step firmware before flashing (default: skip build)

Commands:
  generate-cert [--pubkey-x X] [--pubkey-y Y] [--ca-cert FILE] [--ca-key FILE]
                Generate device certificate (no device needed)
  print-info    Read ATECC608B chip info via secure_cert_mfg.py

Examples:
  $0 1                   # flash step 1 (must be pre-built)
  $0 1 --build           # build then flash step 1
  $0 generate-cert --pubkey-x <hex> --pubkey-y <hex>
  DEVICE_PORT=/dev/ttyACM1 $0 3
EOF
    exit 1
fi

CMD="$1"; shift

OS="$(uname)"
COMPOSE_FILES=(-f docker-compose.provision.yml)
TMP_OVERRIDE=""

cleanup() {
    [ -n "$TMP_OVERRIDE" ] && rm -f "$TMP_OVERRIDE"
}
trap cleanup EXIT INT TERM

# ---------------------------------------------------------------------------
# Commands that don't need a serial device
# ---------------------------------------------------------------------------

if [ "$CMD" = "generate-cert" ]; then
    docker compose "${COMPOSE_FILES[@]}" run --rm \
        provision \
        bash scripts/provision_atecc608b/generate_device_cert.sh "$@"
    exit 0
fi

# ---------------------------------------------------------------------------
# Commands that need serial access
# ---------------------------------------------------------------------------

detect_device_port --required

echo "=== Provision step: $CMD ==="
echo "  Device: $DEVICE_PORT"
echo ""

case "$OS" in
    # -----------------------------------------------------------------------
    # macOS: Docker Desktop cannot pass USB serial into containers.
    # Build inside Docker; flash and monitor on the host via esptool.py.
    # (Same pattern as run_system_tests_docker.sh on Darwin.)
    # -----------------------------------------------------------------------
    Darwin)
        COMPOSE_FILES+=(-f docker-compose.provision.macos.yml)

        case "$CMD" in
            1|2|3|4|5|6|7)
                DIR="$(step_to_dir "$CMD")"
                STEP_BUILD_DIR="$REPO_ROOT/scripts/provision_atecc608b/$DIR/build"

                if [ -n "$BUILD_FLAG" ]; then
                    echo "=== Building $DIR in Docker ==="
                    docker compose "${COMPOSE_FILES[@]}" run --rm \
                        provision \
                        bash -c "cd /project/scripts/provision_atecc608b/$DIR && idf.py set-target esp32c6 && idf.py build"
                    echo ""
                fi

                if [ ! -f "$STEP_BUILD_DIR/flash_project_args" ]; then
                    echo "ERROR: Firmware not built. Run with --build first." >&2
                    exit 1
                fi

                echo "=== Flashing $DIR to $DEVICE_PORT ==="
                (cd "$STEP_BUILD_DIR" && \
                 esptool.py -p "$DEVICE_PORT" \
                     --before default_reset --after hard_reset \
                     write_flash $(cat flash_project_args))

                echo ""
                echo "=== Monitoring (Ctrl+] to exit) ==="
                python3 -m serial.tools.miniterm --raw "$DEVICE_PORT" 115200
                ;;
            print-info)
                if ! command -v secure_cert_mfg.py &>/dev/null; then
                    echo "ERROR: secure_cert_mfg.py not found. Install esp-idf-nvs-partition-gen or esp-cryptoauthlib tools." >&2
                    exit 1
                fi
                secure_cert_mfg.py --port "$DEVICE_PORT" --type --i2c-sda-pin 6 --i2c-scl-pin 7 --target_chip esp32c6
                ;;
            *)
                echo "ERROR: Unknown step or command: $CMD" >&2
                echo "  Steps 1-7 or: generate-cert, print-info" >&2
                exit 1
                ;;
        esac
        ;;

    # -----------------------------------------------------------------------
    # Linux: bind-mount the serial device directly into the container.
    # -----------------------------------------------------------------------
    *)
        TMP_OVERRIDE="$(mktemp /tmp/docker-compose-provision-device.XXXXXX.yml)"
        cat > "$TMP_OVERRIDE" <<EOF
services:
  provision:
    devices:
      - "${DEVICE_PORT}:${DEVICE_PORT}"
EOF
        COMPOSE_FILES+=(-f "$TMP_OVERRIDE")

        # Run as current user so build artifacts are owned correctly (matches docker-build.sh).
        USER_FLAG=(--user "$(id -u)")

        case "$CMD" in
            1|2|3|4|5|6|7)
                docker compose "${COMPOSE_FILES[@]}" run --rm \
                    "${USER_FLAG[@]}" \
                    -e DEVICE_PORT="$DEVICE_PORT" \
                    provision \
                    bash scripts/provision_atecc608b/flash_step.sh "$CMD" ${BUILD_FLAG}
                ;;
            print-info)
                docker compose "${COMPOSE_FILES[@]}" run --rm \
                    "${USER_FLAG[@]}" \
                    -e DEVICE_PORT="$DEVICE_PORT" \
                    provision \
                    bash scripts/provision_atecc608b/print_device_info.sh
                ;;
            *)
                echo "ERROR: Unknown step or command: $CMD" >&2
                echo "  Steps 1-7 or: generate-cert, print-info" >&2
                exit 1
                ;;
        esac
        ;;
esac
