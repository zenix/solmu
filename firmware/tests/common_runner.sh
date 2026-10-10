#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# common_runner.sh — Shared functions for test runner scripts.
#
# Sourced by run_unit_tests.sh, run_system_tests.sh, run_load_tests.sh.
# Requires REPO_ROOT to be set before sourcing.

export IDF_CCACHE_ENABLE=1

# Default device shortname — overridden by --device or DEVICE_SHORTNAME env var.
DEVICE_SHORTNAME="${DEVICE_SHORTNAME:-default}"
export DEVICE_SHORTNAME

# ---------------------------------------------------------------------------
# _find_nvs_gen — Print path/command to nvs_partition_gen.py, or return 1.
#   Tries: pip standalone → python module → IDF installation.
# ---------------------------------------------------------------------------
_find_nvs_gen() {
    # Pip-installed standalone (esp-idf-nvs-partition-gen package)
    if command -v nvs_partition_gen.py &>/dev/null; then
        echo "nvs_partition_gen.py"
        return 0
    fi
    # Python module form
    if python3 -m esp_idf_nvs_partition_gen --help &>/dev/null 2>&1; then
        echo "python3 -m esp_idf_nvs_partition_gen"
        return 0
    fi
    # IDF installation fallback
    if [ -n "${IDF_PATH:-}" ]; then
        local idf_nvs="$IDF_PATH/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py"
        if [ -f "$idf_nvs" ]; then
            echo "$idf_nvs"
            return 0
        fi
    fi
    return 1
}

# ---------------------------------------------------------------------------
# source_idf_env — Find and source ESP-IDF export.sh (native IDF path only).
# Not needed when using Docker build (docker-build.sh).
# ---------------------------------------------------------------------------
source_idf_env() {
    if [ -n "${IDF_PATH:-}" ]; then
        return 0
    fi

    local candidate
    for candidate in \
        "$HOME/.espressif/esp-idf" \
        "$HOME/.espressif/v5.5.3/esp-idf" \
        "$HOME/.espressif/v5.4/esp-idf" \
        "$HOME/.espressif/v5.3/esp-idf" \
        "$HOME/.espressif/frameworks/esp-idf" \
        "$HOME/esp/esp-idf" \
        "$REPO_ROOT/../esp-idf"; do
        if [ -f "$candidate/export.sh" ]; then
            echo "Sourcing ESP-IDF from $candidate"
            # shellcheck source=/dev/null
            . "$candidate/export.sh" 2>/dev/null
            return 0
        fi
    done

    echo "ERROR: IDF_PATH not set. Source ESP-IDF first, e.g.:" >&2
    echo "  . \$HOME/.espressif/v5.5.3/esp-idf/export.sh" >&2
    exit 1
}

# ---------------------------------------------------------------------------
# setup_logging <log_dir>
#   Creates timestamped log file, tees all output to it.
#   Sets RUNNER_LOG to the log file path.
# ---------------------------------------------------------------------------
setup_logging() {
    local log_dir="${REPO_ROOT}/${1:-.test_logs}"
    mkdir -p "$log_dir"
    RUNNER_LOG="${log_dir}/run_$(date +%Y%m%d_%H%M%S).log"
    exec > >(tee -a "$RUNNER_LOG") 2>&1
    echo "Log: $RUNNER_LOG"
}

# ---------------------------------------------------------------------------
# detect_device_port [--required]
#   Auto-detects device port if DEVICE_PORT is not already set.
#   Portable: probes macOS /dev/cu.* patterns before Linux /dev/tty* patterns.
#   --required: exit with error if no device found (no fallback).
# ---------------------------------------------------------------------------
detect_device_port() {
    # shellcheck source=../scripts/detect_serial_port.sh
    . "$REPO_ROOT/scripts/detect_serial_port.sh"
    detect_device_port "$@"
}

# ---------------------------------------------------------------------------
# build_firmware <build_dir> [--fullclean]
#   Builds ESP-IDF firmware via Docker (docker-build.sh).
#   Falls back to native idf.py if IDF_PATH is set (e.g. after source activate.sh).
#   Skips if SKIP_BUILD is set to a non-empty value.
#   --fullclean / --clean: remove build/ and sdkconfig before building.
# ---------------------------------------------------------------------------
build_firmware() {
    local build_dir="$1"
    local fullclean=0
    [ "${2:-}" = "--fullclean" ] && fullclean=1
    [ "${2:-}" = "--clean"     ] && fullclean=1

    if [ -n "${SKIP_BUILD:-}" ]; then
        echo "=== Skipping build (--skip-build) ==="
        return 0
    fi

    # Determine project subdir relative to REPO_ROOT (empty = repo root)
    local project_subdir=""
    if [ "$build_dir" != "$REPO_ROOT" ]; then
        project_subdir="${build_dir#"$REPO_ROOT/"}"
    fi

    if [ -n "${IDF_PATH:-}" ] && command -v idf.py &>/dev/null; then
        # Native IDF path (user has sourced activate.sh)
        local target="${IDF_TARGET:-esp32c6}"
        echo "=== Building firmware natively (target=$target) ==="
        cd "$build_dir"
        if [ "$fullclean" -eq 1 ]; then
            idf.py fullclean 2>/dev/null || rm -rf build
            rm -f sdkconfig
        fi
        [ ! -f "sdkconfig" ] && idf.py set-target "$target"
        idf.py build
        cd "$REPO_ROOT"
    else
        # Docker build path (default for both macOS and Ubuntu)
        echo "=== Building firmware in Docker ==="
        local docker_args=()
        [ -n "$project_subdir" ] && docker_args+=(--project-dir "$project_subdir")
        [ "$fullclean" -eq 1 ]   && docker_args+=(--clean)
        "$REPO_ROOT/docker-build.sh" "${docker_args[@]}"
    fi
}

# ---------------------------------------------------------------------------
# flash_firmware <build_dir> <port>
#   Flashes firmware from <build_dir>/build/ to device on <port>.
#   Uses idf.py flash if IDF is available, else esptool.py with flash_args.
# ---------------------------------------------------------------------------
flash_firmware() {
    local build_dir="$1"
    local port="$2"
    echo "=== Flashing firmware to $port ==="

    if [ -n "${IDF_PATH:-}" ] && command -v idf.py &>/dev/null; then
        cd "$build_dir"
        idf.py -p "$port" flash
    else
        # Use flash_project_args generated by idf.py build.
        # Paths inside flash_project_args are relative to the build/ directory,
        # so cd there before invoking esptool.
        cd "$build_dir/build"
        local flash_args=""
        for candidate in "flash_project_args" "flash_args"; do
            [ -f "$candidate" ] && { flash_args="$candidate"; break; }
        done
        if [ -z "$flash_args" ]; then
            echo "ERROR: Flash args not found in $build_dir/build/. Run build first." >&2
            cd "$REPO_ROOT"
            return 1
        fi
        esptool.py -p "$port" --before default_reset --after hard_reset \
            write_flash $(cat "$flash_args")
    fi
    cd "$REPO_ROOT"
}

# ---------------------------------------------------------------------------
# append_wifi_to_csv <csv_file>
#   Appends WiFi namespace entries to an NVS CSV file.
#   Reads SSID/password from tests/system/.wifi_credentials.
#   If tests/system/.wifi_prov_key exists (hex ATECC slot 15 key),
#   also appends HMAC + nonce for boot-time verification.
#   No-op if .wifi_credentials does not exist.
# ---------------------------------------------------------------------------
append_wifi_to_csv() {
    local csv_file="$1"

    # Allow tests to suppress WiFi injection (e.g. WiFi CLI tests that need factory state)
    if [ "${SKIP_WIFI_INJECT:-}" = "1" ]; then
        return 0
    fi

    local cred_file="${REPO_ROOT}/tests/system/devices/${DEVICE_SHORTNAME}/.wifi_credentials"

    if [ ! -f "$cred_file" ]; then
        return 0
    fi

    local wifi_ssid="" wifi_pass=""
    while IFS='=' read -r key value; do
        case "$key" in
            WIFI_SSID) wifi_ssid="$value" ;;
            WIFI_PASS) wifi_pass="$value" ;;
        esac
    done < "$cred_file"

    if [ -z "$wifi_ssid" ]; then
        echo "WARNING: .wifi_credentials found but WIFI_SSID is empty — skipping WiFi injection" >&2
        return 0
    fi

    echo "wifi,namespace,," >> "$csv_file"
    echo "ssid,data,string,${wifi_ssid}" >> "$csv_file"
    echo "password,data,string,${wifi_pass}" >> "$csv_file"
    echo "locked,data,u8,0" >> "$csv_file"

    local key_file="${REPO_ROOT}/tests/system/devices/${DEVICE_SHORTNAME}/.wifi_prov_key"
    if [ -f "$key_file" ]; then
        # Generate nonce, compute HMAC, append to CSV
        local nonce_hex hmac_hex nonce_b64 hmac_b64
        nonce_hex=$(python3 -c "import os; print(os.urandom(32).hex())")
        hmac_hex=$(python3 -c "
import hmac, hashlib
key = bytes.fromhex(open('${key_file}').read().strip())
data = bytes.fromhex('${nonce_hex}') + '${wifi_ssid}'.encode() + '${wifi_pass}'.encode()
print(hmac.new(key, data, hashlib.sha256).hexdigest())
")
        nonce_b64=$(python3 -c "import base64; print(base64.b64encode(bytes.fromhex('${nonce_hex}')).decode())")
        hmac_b64=$(python3 -c "import base64; print(base64.b64encode(bytes.fromhex('${hmac_hex}')).decode())")

        echo "nonce,data,base64,${nonce_b64}" >> "$csv_file"
        echo "hmac,data,base64,${hmac_b64}" >> "$csv_file"
        echo "  WiFi injected with HMAC (SSID: $wifi_ssid)" >&2
    else
        echo "  WiFi injected without HMAC (SSID: $wifi_ssid)" >&2
    fi
}

# ---------------------------------------------------------------------------
# flash_wifi_nvs <port>
#   Generates a WiFi-only NVS partition and flashes it to 0x9000.
#   For use by fw.sh and run_unit_tests.sh which don't use gen_nvs_image().
#   No-op if .wifi_credentials does not exist.
# ---------------------------------------------------------------------------
flash_wifi_nvs() {
    local port="$1"
    local cred_file="${REPO_ROOT}/tests/system/devices/${DEVICE_SHORTNAME}/.wifi_credentials"

    if [ ! -f "$cred_file" ]; then
        return 0
    fi

    echo "=== Injecting WiFi credentials into NVS ==="

    # Find nvs_partition_gen.py: pip standalone first, then IDF fallback
    local nvs_gen
    nvs_gen="$(_find_nvs_gen)" || {
        echo "WARNING: nvs_partition_gen.py not found — skipping WiFi NVS flash" >&2
        echo "  Install with: pip3 install esp-idf-nvs-partition-gen" >&2
        return 0
    }

    local tmp_dir="${REPO_ROOT}/.wifi_nvs_tmp"
    rm -rf "$tmp_dir"
    mkdir -p "$tmp_dir"

    local csv_file="${tmp_dir}/wifi_nvs.csv"
    echo "key,type,encoding,value" > "$csv_file"
    append_wifi_to_csv "$csv_file"

    local nvs_bin="${tmp_dir}/wifi_nvs.bin"
    # nvs_gen may be "python3 -m ..." or a direct path; use eval to handle both
    eval "$nvs_gen generate '$csv_file' '$nvs_bin' 24576" \
        >"${tmp_dir}/nvs_gen.log" 2>&1 || {
        echo "ERROR: WiFi NVS generation failed:" >&2
        cat "${tmp_dir}/nvs_gen.log" >&2
        rm -rf "$tmp_dir"
        return 1
    }

    esptool.py -p "$port" write_flash 0x9000 "$nvs_bin"
    rm -rf "$tmp_dir"

    # Wait for port to reappear after reset
    local wait_count=0
    while [ ! -r "$port" ] && [ "$wait_count" -lt 10 ]; do
        sleep 1
        wait_count=$(( wait_count + 1 ))
    done
    sleep 1
}
