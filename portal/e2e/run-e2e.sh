#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

#
# Run Config-UI E2E tests.
#
# Usage:
#   ./run-e2e.sh                         # smoke tests (no device needed)
#   ./run-e2e.sh smoke                   # same as above
#   ./run-e2e.sh tier1                   # full-UI tests (device required)
#   ./run-e2e.sh tier1 --test 09          # only test 09 (by file number)
#   ./run-e2e.sh tier1 --test 'wifi'     # only wifi tests in tier1
#   ./run-e2e.sh all -g 'HMAC'           # only HMAC tests across all tiers
#   ./run-e2e.sh docker                  # smoke in Docker container
#   ./run-e2e.sh docker all             # full suite in Docker container
#   ./run-e2e.sh provision              # flash device with OTA-ready config
#
# Services are torn down automatically after each run.
#
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CONFIG_UI_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
REPO_ROOT="$(cd "$CONFIG_UI_DIR/.." && pwd)"
COMPOSE_BASE="$CONFIG_UI_DIR/docker-compose.yml"
COMPOSE_E2E="$CONFIG_UI_DIR/docker-compose.e2e.yml"

# ── Detect LAN IP ───────────────────────────────────────────────
detect_lan_ip() {
  local ip=""
  # Try ip route first (Linux)
  if command -v ip &>/dev/null; then
    ip=$(ip route get 1.1.1.1 2>/dev/null | awk '{for(i=1;i<=NF;i++) if($i=="src") print $(i+1)}' | head -1)
  fi
  # Fallback: hostname -I
  if [[ -z "$ip" ]] && command -v hostname &>/dev/null; then
    ip=$(hostname -I 2>/dev/null | awk '{print $1}')
  fi
  echo "${ip:-127.0.0.1}"
}

HOST_IP="${HOST_IP:-$(detect_lan_ip)}"
export HOST_IP

# ── Parse arguments ─────────────────────────────────────────────
MODE="${1:-smoke}"
TIER="${2:-}"
GREP_PATTERN=""
TEST_FILTER=""
SPEC_FILTER=""
EXTRA_ARGS=()

# Parse --test / --grep / -g flags from any position
args=()
while [[ $# -gt 0 ]]; do
  case "$1" in
    --test)
      # Number (e.g. "09") → match by filename prefix within a tier.
      # Text (e.g. "vpn") → match spec filenames containing the text.
      # Comma-separated (e.g. "vpn-deploy,vpn-profiles") → multiple file matches.
      if [[ "$2" =~ ^[0-9]+$ ]]; then
        TEST_FILTER="$2"
      else
        SPEC_FILTER="$2"
      fi
      shift 2
      ;;
    -g|--grep)
      GREP_PATTERN="$2"
      shift 2
      ;;
    -h|--help)
      args+=("$1")
      shift
      ;;
    --*)
      EXTRA_ARGS+=("$1")
      shift
      ;;
    *)
      args+=("$1")
      shift
      ;;
  esac
done
MODE="${args[0]:-smoke}"
TIER="${args[1]:-}"

# ── Logging to file ──────────────────────────────────────────────
E2E_LOG="$SCRIPT_DIR/e2e-run.log"
# Tee all stdout+stderr to the log file while preserving terminal output
exec > >(tee -a "$E2E_LOG") 2>&1
echo ""
echo "========================================"
echo "  e2e run started: $(date -Iseconds)"
echo "  args: ${args[*]:-} SPEC_FILTER=$SPEC_FILTER TEST_FILTER=$TEST_FILTER GREP=$GREP_PATTERN"
echo "========================================"

# ── Colors ──────────────────────────────────────────────────────
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
CYAN='\033[0;36m'
NC='\033[0m'

info()  { echo -e "${CYAN}[e2e]${NC} $*"; }
ok()    { echo -e "${GREEN}[e2e]${NC} $*"; }
warn()  { echo -e "${YELLOW}[e2e]${NC} $*"; }
err()   { echo -e "${RED}[e2e]${NC} $*" >&2; }

# ── Ensure Config-UI services are running ───────────────────────
# Accept compose files as arguments so we always use the same files
# that the test run will use (avoids Docker Compose config mismatches).
ensure_services() {
  local compose_files=("$@")
  if [[ ${#compose_files[@]} -eq 0 ]]; then
    compose_files=("-f" "$COMPOSE_BASE")
  fi

  info "Checking Config-UI services..."

  # Always (re)build and start — ensures code changes in backend/frontend are picked up.
  # Docker layer caching keeps this fast when nothing changed.
  info "Starting Config-UI services (postgres, backend, frontend, mosquitto)..."
  docker compose "${compose_files[@]}" up -d --build backend frontend mosquitto --wait

  # Wait for backend API
  local retries=15
  while (( retries > 0 )); do
    if curl -sf http://localhost:8000/api/settings >/dev/null 2>&1; then
      ok "Backend API is ready"
      break
    fi
    retries=$((retries - 1))
    info "Waiting for backend... ($retries attempts left)"
    sleep 2
  done
  if (( retries == 0 )); then
    err "Backend API not reachable at http://localhost:8000"
    exit 1
  fi

  # Wait for frontend (Next.js compiles pages on first request — can be slow)
  retries=30
  while (( retries > 0 )); do
    if curl -s --max-time 10 -o /dev/null -w '%{http_code}' http://localhost:3000 2>/dev/null | grep -q '^[23]'; then
      ok "Frontend is ready"
      return
    fi
    retries=$((retries - 1))
    info "Waiting for frontend... ($retries attempts left)"
    sleep 3
  done

  err "Frontend not reachable at http://localhost:3000"
  exit 1
}

# ── Auto-detect DEVICE_IP from mosquitto logs ─────────────────
# The ESP32 connects to mosquitto over WiFi. Mosquitto's verbose log
# prints "New connection from <ip>:<port>". We filter out Docker
# bridge IPs (172.x) and localhost to find the device.
detect_device_ip() {
  if [[ -n "${DEVICE_IP:-}" ]]; then
    ok "DEVICE_IP=$DEVICE_IP (from env)"
    return
  fi

  info "Auto-detecting device IP from mosquitto logs..."

  # Give the device a few seconds to connect after broker starts
  local attempt ip=""
  for attempt in 1 2 3 4 5; do
    ip=$(docker compose -f "$COMPOSE_BASE" -f "$COMPOSE_E2E" logs mosquitto 2>/dev/null \
      | grep -oP 'New connection from \K[\d.]+' \
      | grep -v '^172\.' \
      | grep -v '^127\.' \
      | grep -v '^10\.' \
      | grep -v "^${HOST_IP//./\\.}$" \
      | sort -u | tail -1)
    if [[ -n "$ip" ]]; then
      break
    fi
    sleep 3
  done

  if [[ -n "$ip" ]]; then
    DEVICE_IP="$ip"
    export DEVICE_IP
    ok "DEVICE_IP=$DEVICE_IP (auto-detected from mosquitto)"
  else
    warn "Could not detect device IP — tests requiring DEVICE_IP will be skipped"
    warn "Set DEVICE_IP=<ip> manually if needed"
  fi
}

# ── Auto-detect BLE availability ──────────────────────────────
detect_ble() {
  if [[ -n "${BLE_AVAILABLE:-}" ]]; then
    return
  fi

  if [[ -d /sys/class/bluetooth ]] && ls /sys/class/bluetooth/hci* &>/dev/null; then
    BLE_AVAILABLE=true
    export BLE_AVAILABLE
    ok "BLE adapter detected"
  fi
}

# ── Install npm dependencies if needed ──────────────────────────
ensure_deps() {
  if [[ ! -d "$SCRIPT_DIR/node_modules" ]]; then
    info "Installing dependencies..."
    (cd "$SCRIPT_DIR" && npm install)
  fi
}

# ── Device provisioning ──────────────────────────────────────────
# Flashes the device with an OTA-ready base config so it can receive
# config pushes via MQTT. Required once before running device tests.
provision_device() {
  # ESP32-C6 uses USB JTAG serial (/dev/ttyACM0), classic ESP32 uses /dev/ttyUSB0
  local device_port="${DEVICE_PORT:-}"
  if [[ -z "$device_port" ]]; then
    if [[ -e /dev/ttyACM0 ]]; then
      device_port=/dev/ttyACM0
    elif [[ -e /dev/ttyUSB0 ]]; then
      device_port=/dev/ttyUSB0
    else
      device_port=/dev/ttyUSB0  # default for error message
    fi
  fi
  local base_config="$SCRIPT_DIR/configs/e2e-ota-base.json"
  local tmp_dir="$SCRIPT_DIR/.provision-tmp"

  info "Provisioning device for e2e tests..."
  info "Device port: $device_port"
  info "HOST_IP: $HOST_IP"

  # Check prerequisites
  if [[ ! -c "$device_port" ]] && [[ ! -e "$device_port" ]]; then
    err "Device port $device_port not found"
    err "Connect the device or set DEVICE_PORT=<port>"
    exit 1
  fi

  if [[ ! -f "$base_config" ]]; then
    err "Base config not found: $base_config"
    exit 1
  fi

  # Find ESP-IDF
  # When running under sudo, $HOME is /root — check the real user's home too
  local real_home="$HOME"
  if [[ -n "${SUDO_USER:-}" ]]; then
    real_home=$(eval echo "~$SUDO_USER")
  fi
  local idf_path="${IDF_PATH:-}"
  if [[ -z "$idf_path" ]]; then
    for candidate in \
        "$real_home/.espressif/esp-idf" \
        "$real_home/.espressif/v5.5.3/esp-idf" \
        "$real_home/.espressif/v5.4/esp-idf" \
        "$real_home/.espressif/v5.3/esp-idf" \
        "$HOME/.espressif/esp-idf" \
        "$HOME/.espressif/v5.5.3/esp-idf" \
        "$REPO_ROOT/../esp-idf"; do
      if [[ -f "$candidate/export.sh" ]]; then
        idf_path="$candidate"
        break
      fi
    done
  fi

  # Add IDF Python venv to PATH (avoids sourcing full export.sh which can hang under sudo)
  if [[ -n "$idf_path" ]]; then
    local idf_python_env
    idf_python_env=$(find "$real_home/.espressif/python_env" -maxdepth 1 -name 'idf*' -type d 2>/dev/null | head -1)
    if [[ -z "$idf_python_env" ]]; then
      idf_python_env=$(find "$HOME/.espressif/python_env" -maxdepth 1 -name 'idf*' -type d 2>/dev/null | head -1)
    fi
    if [[ -n "$idf_python_env" && -d "$idf_python_env/bin" ]]; then
      export PATH="$idf_python_env/bin:$PATH"
      info "Using ESP-IDF tools from $idf_python_env"
    fi
  fi

  if [[ -z "$idf_path" ]]; then
    err "ESP-IDF not found. Set IDF_PATH or install ESP-IDF."
    exit 1
  fi

  local nvs_gen="$idf_path/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py"
  if [[ ! -f "$nvs_gen" ]]; then
    err "nvs_partition_gen.py not found at $nvs_gen"
    exit 1
  fi

  # Resolve config (replace broker.emqx.io placeholder with HOST_IP)
  rm -rf "$tmp_dir"
  mkdir -p "$tmp_dir"
  local resolved_json="$tmp_dir/e2e-ota-resolved.json"
  sed "s|broker\.emqx\.io|${HOST_IP}|g" "$base_config" > "$resolved_json"
  info "Resolved config:"
  cat "$resolved_json"

  # Generate NVS CSV and binary
  local csv_file="$tmp_dir/nvs_gen.csv"
  cat > "$csv_file" <<ENDCSV
key,type,encoding,value
cfg_user,namespace,,
config_0,file,binary,${resolved_json}
config__n,data,u8,1
ENDCSV

  # Append WiFi credentials if available
  local wifi_cred="$REPO_ROOT/firmware/tests/system/.wifi_credentials"
  if [[ -f "$wifi_cred" ]]; then
    local wifi_ssid="" wifi_pass=""
    while IFS='=' read -r wkey wval; do
      case "$wkey" in
        WIFI_SSID) wifi_ssid="$wval" ;;
        WIFI_PASS) wifi_pass="$wval" ;;
      esac
    done < "$wifi_cred"

    if [[ -n "$wifi_ssid" ]]; then
      echo "wifi,namespace,," >> "$csv_file"
      echo "ssid,data,string,${wifi_ssid}" >> "$csv_file"
      echo "password,data,string,${wifi_pass}" >> "$csv_file"
      echo "locked,data,u8,0" >> "$csv_file"

      local wifi_key_file="$REPO_ROOT/firmware/tests/system/.wifi_prov_key"
      if [[ -f "$wifi_key_file" ]]; then
        local nonce_hex hmac_hex nonce_b64 hmac_b64
        nonce_hex=$(python3 -c "import os; print(os.urandom(32).hex())")
        hmac_hex=$(python3 -c "
import hmac, hashlib
key = bytes.fromhex(open('${wifi_key_file}').read().strip())
data = bytes.fromhex('${nonce_hex}') + '${wifi_ssid}'.encode() + '${wifi_pass}'.encode()
print(hmac.new(key, data, hashlib.sha256).hexdigest())
")
        nonce_b64=$(python3 -c "import base64; print(base64.b64encode(bytes.fromhex('${nonce_hex}')).decode())")
        hmac_b64=$(python3 -c "import base64; print(base64.b64encode(bytes.fromhex('${hmac_hex}')).decode())")
        echo "nonce,data,base64,${nonce_b64}" >> "$csv_file"
        echo "hmac,data,base64,${hmac_b64}" >> "$csv_file"
        info "WiFi injected with HMAC (SSID: $wifi_ssid)"
      else
        info "WiFi injected without HMAC (SSID: $wifi_ssid)"
      fi
    fi
  fi

  local nvs_bin="$tmp_dir/e2e_nvs.bin"
  info "Generating NVS image..."
  python3 "$nvs_gen" generate "$csv_file" "$nvs_bin" 24576 \
      >"$tmp_dir/nvs_gen.log" 2>&1 || {
    err "NVS generation failed:"
    cat "$tmp_dir/nvs_gen.log" >&2
    exit 1
  }
  ok "NVS image generated"

  # Flash NVS partition (offset 0x9000, same as system tests)
  info "Flashing NVS to device..."
  esptool.py -p "$device_port" write_flash 0x9000 "$nvs_bin"

  # Wait for device port to reappear after reset
  local wait_count=0
  while [[ ! -r "$device_port" ]] && (( wait_count < 10 )); do
    sleep 1
    wait_count=$((wait_count + 1))
  done

  # Give device time to boot and connect OTA MQTT
  info "Waiting for device to boot..."
  sleep 8

  ok "Device provisioned with OTA-ready config"
  ok "  ota_broker: mqtt://${HOST_IP}:1883"
  ok "  Device will subscribe to config/update on mosquitto"
  echo ""
  info "You can now run device-requiring tests:"
  info "  ./run-e2e.sh tier1"
  info "  ./run-e2e.sh docker tier1"
}

# ── Teardown services after test run ───────────────────────────
teardown_services() {
  info "Tearing down services..."
  docker compose -f "$COMPOSE_BASE" -f "$COMPOSE_E2E" --profile influxdb down --remove-orphans 2>/dev/null || true
  ok "Services stopped"
}

# ── Resolve numeric test filter to a filename ─────────────────
# Given a number like "09", finds the matching spec file (e.g. 09-wifi-provision.spec.ts)
# and returns just the filename. Works for any tier directory.
resolve_test_file() {
  local num="$1" dir="$2"
  local padded
  padded=$(printf '%02d' "$((10#$num))")
  local match
  match=$(find "$SCRIPT_DIR/$dir" -maxdepth 1 -name "${padded}-*.spec.ts" 2>/dev/null | head -1)
  if [[ -z "$match" ]]; then
    err "No test file matching ${padded}-* in $dir"
    exit 1
  fi
  basename "$match"
}

# ── Resolve spec file filter to matching spec files ───────────
# Given a comma-separated pattern like "vpn-deploy,ble", finds all
# matching *.spec.ts files across test directories and returns them
# space-separated.  Searches in $1 (directory) or all test dirs.
resolve_spec_filter() {
  local filter="$1" search_dir="${2:-}"
  local search_dirs=()
  if [[ -n "$search_dir" ]]; then
    search_dirs=("$SCRIPT_DIR/$search_dir")
  else
    search_dirs=("$SCRIPT_DIR/tests/tier1-full-ui" "$SCRIPT_DIR/tests/tier2-api-push" "$SCRIPT_DIR/tests/smoke")
  fi

  local matches=()
  local oldIFS="$IFS"
  IFS=','
  for pattern in $filter; do
    IFS="$oldIFS"
    pattern=$(echo "$pattern" | xargs)  # trim whitespace
    for dir in "${search_dirs[@]}"; do
      while IFS= read -r -d '' f; do
        matches+=("${f#$SCRIPT_DIR/}")
      done < <(find "$dir" -maxdepth 1 -name "*${pattern}*.spec.ts" -print0 2>/dev/null)
    done
  done
  IFS="$oldIFS"

  if [[ ${#matches[@]} -eq 0 ]]; then
    err "No spec files matching '$filter'"
    exit 1
  fi

  echo "${matches[*]}"
}

# ── Start optional InfluxDB service ───────────────────────────
# Starts the InfluxDB container (docker-compose profile) when running
# influxdb-related tests or full tier2/all suites.
maybe_start_influxdb() {
  local need_influxdb=false

  # Check if test filter matches influxdb
  if [[ "${SPEC_FILTER:-}" == *influxdb* ]]; then
    need_influxdb=true
  fi

  # Also start for full tier2 or all runs
  case "${1:-}" in
    tier2|all) need_influxdb=true ;;
  esac

  if $need_influxdb; then
    info "Starting InfluxDB for influxdb egress tests..."
    docker compose -f "$COMPOSE_BASE" -f "$COMPOSE_E2E" --profile influxdb up -d influxdb

    # Wait for health
    local retries=15
    while (( retries > 0 )); do
      if curl -sf http://localhost:8086/health >/dev/null 2>&1; then
        ok "InfluxDB is ready"
        return
      fi
      retries=$((retries - 1))
      sleep 2
    done
    warn "InfluxDB health check timed out — influxdb tests may fail"
  fi
}

# ── Build extra Playwright CLI args ────────────────────────────
# Adds --grep if --test/-g was passed, plus any extra flags.
# Sets PW_EXTRA (flags) and PW_FILE_FILTER (resolved filename, may be empty).
build_pw_args() {
  PW_EXTRA=()
  PW_FILE_FILTER=""
  if [[ -n "$GREP_PATTERN" ]]; then
    PW_EXTRA+=(--grep "$GREP_PATTERN")
  fi
  PW_EXTRA+=("${EXTRA_ARGS[@]+"${EXTRA_ARGS[@]}"}")
}

# ── Native (non-Docker) test run ────────────────────────────────
run_native() {
  local tier="${1:-smoke}"

  ensure_services -f "$COMPOSE_BASE" -f "$COMPOSE_E2E"
  ensure_deps
  detect_device_ip
  detect_ble
  maybe_start_influxdb "$tier"
  trap teardown_services EXIT

  info "HOST_IP=$HOST_IP"
  echo ""

  build_pw_args

  # Determine test path
  local test_path tier_dir
  if [[ -n "$SPEC_FILTER" ]]; then
    # --test with a name overrides tier selection
    test_path=$(resolve_spec_filter "$SPEC_FILTER" "")
  else
    case "$tier" in
      smoke) test_path="--project=smoke" ;;
      tier1) tier_dir="tests/tier1-full-ui" ;;
      tier2) tier_dir="tests/tier2-api-push" ;;
      ota)   test_path="--grep @ota" ;;
      all)   tier_dir="" ;;
      *)
        err "Unknown tier: $tier"
        echo "  Valid tiers: smoke, tier1, tier2, ota, all"
        exit 1
        ;;
    esac

    if [[ -n "$TEST_FILTER" && -n "${tier_dir:-}" ]]; then
      test_path="${tier_dir}/$(resolve_test_file "$TEST_FILTER" "$tier_dir")"
    elif [[ -n "${tier_dir+x}" ]]; then
      test_path="${tier_dir}"
    fi
  fi

  info "Running: npx playwright test $test_path ${PW_EXTRA[*]+"${PW_EXTRA[*]}"}"
  # shellcheck disable=SC2086
  (cd "$SCRIPT_DIR" && npx playwright test $test_path "${PW_EXTRA[@]+"${PW_EXTRA[@]}"}")
}

# ── Docker test run ─────────────────────────────────────────────
run_docker() {
  local tier="${1:-smoke}"

  ensure_services -f "$COMPOSE_BASE" -f "$COMPOSE_E2E"
  detect_device_ip
  detect_ble
  maybe_start_influxdb "$tier"
  trap teardown_services EXIT

  # Create output directories so bind mounts work (Docker would create them as root otherwise)
  mkdir -p "$SCRIPT_DIR/test-results" "$SCRIPT_DIR/playwright-report"

  info "HOST_IP=$HOST_IP"
  info "Results will be in: $SCRIPT_DIR/test-results/"
  info "Report will be in:  $SCRIPT_DIR/playwright-report/"
  echo ""

  build_pw_args

  local test_path tier_dir svc="e2e"
  if [[ -n "$SPEC_FILTER" ]]; then
    test_path=$(resolve_spec_filter "$SPEC_FILTER" "")
  else
    case "$tier" in
      smoke) test_path="--project=smoke"; svc="e2e-smoke" ;;
      tier1) tier_dir="tests/tier1-full-ui" ;;
      tier2) tier_dir="tests/tier2-api-push" ;;
      ota)   test_path="--grep @ota" ;;
      all)   tier_dir="" ;;
      *)
        err "Unknown tier: $tier"
        echo "  Valid tiers: smoke, tier1, tier2, ota, all"
        exit 1
        ;;
    esac

    if [[ -n "$TEST_FILTER" && -n "${tier_dir:-}" ]]; then
      test_path="${tier_dir}/$(resolve_test_file "$TEST_FILTER" "$tier_dir")"
    elif [[ -n "${tier_dir+x}" ]]; then
      test_path="${tier_dir}"
    fi
  fi

  info "Running: npx playwright test $test_path ${PW_EXTRA[*]+"${PW_EXTRA[*]}"}"
  # shellcheck disable=SC2086
  docker compose -f "$COMPOSE_BASE" -f "$COMPOSE_E2E" run --rm --build "$svc" \
    npx playwright test $test_path "${PW_EXTRA[@]+"${PW_EXTRA[@]}"}"
}

# ── Cleanup helpers ─────────────────────────────────────────────
run_cleanup() {
  info "Stopping e2e Docker services..."
  docker compose -f "$COMPOSE_BASE" -f "$COMPOSE_E2E" down mosquitto e2e e2e-smoke 2>/dev/null || true
  ok "Cleaned up"
}

run_down() {
  info "Tearing down all services..."
  # Use only the base compose file — e2e containers are --rm and auto-remove.
  # Including the e2e compose file would force Docker to resolve build contexts.
  docker compose -f "$COMPOSE_BASE" down --remove-orphans "$@"
  ok "All services stopped"
}

# ── Main ────────────────────────────────────────────────────────
case "$MODE" in
  docker)
    case "${TIER:-smoke}" in
      down)      run_down ;;
      down-v)    run_down -v ;;
      provision) provision_device ;;
      *)         run_docker "${TIER:-smoke}" ;;
    esac
    ;;
  clean|cleanup)
    run_cleanup
    ;;
  down)
    run_down
    ;;
  down-v)
    run_down -v
    ;;
  provision)
    provision_device
    ;;
  smoke|tier1|tier2|ota|all)
    run_native "$MODE"
    ;;
  -h|--help|help)
    echo "Usage: $(basename "$0") [MODE] [TIER]"
    echo ""
    echo "Modes:"
    echo "  smoke          Smoke tests, no device needed (default)"
    echo "  tier1          Tier 1 full-UI tests (device required)"
    echo "  tier2          Tier 2 API-seeded tests (device required)"
    echo "  ota            OTA tests only (device required)"
    echo "  all            Full test suite (device required)"
    echo "  provision      Flash device with OTA-ready config (run once before device tests)"
    echo "  docker         Run in Docker container (add tier: docker smoke, docker all)"
    echo "  docker down    Tear down all Docker services"
    echo "  docker down-v  Tear down all Docker services + remove volumes"
    echo "  cleanup        Stop e2e Docker services"
    echo "  down           Tear down all services (docker compose down)"
    echo "  down-v         Tear down all services + remove volumes"
    echo ""
    echo "Options:"
    echo "  --test N        Run test file by number (e.g. --test 09)"
    echo "  --test NAME     Run spec files matching NAME (e.g. --test vpn-deploy)"
    echo "  --test A,B      Run multiple spec files (e.g. --test vpn-deploy,vpn-profiles)"
    echo "  --grep PATTERN  Grep on test names (Playwright --grep)"
    echo "  -g PATTERN      Same as --grep"
    echo ""
    echo "Examples:"
    echo "  ./run-e2e.sh provision             # flash device with OTA-ready config"
    echo "  ./run-e2e.sh tier1                 # full-UI tests natively"
    echo "  ./run-e2e.sh tier1 --test 09       # only test 09 (wifi-provision)"
    echo "  ./run-e2e.sh all --test vpn        # all VPN spec files across tiers"
    echo "  ./run-e2e.sh all --test vpn-deploy,vpn-profiles  # two specific specs"
    echo "  ./run-e2e.sh tier2 --test ble      # BLE specs in tier2 only"
    echo "  ./run-e2e.sh all -g 'HMAC'         # only HMAC tests across all tiers"
    echo "  ./run-e2e.sh docker tier1          # full-UI tests in Docker"
    echo "  ./run-e2e.sh docker                # smoke in Docker"
    echo "  ./run-e2e.sh docker all            # full suite in Docker"
    echo "  ./run-e2e.sh docker down           # tear down all services"
    echo "  ./run-e2e.sh docker down-v         # tear down + remove volumes"
    echo ""
    echo "Environment (auto-detected when possible):"
    echo "  HOST_IP        LAN IP (auto-detected: $HOST_IP)"
    echo "  DEVICE_IP      Device WiFi IP (auto-detected from mosquitto logs)"
    echo "  BLE_AVAILABLE  BLE adapter present (auto-detected from /sys/class/bluetooth)"
    echo "  DEVICE_PORT    Serial port for provisioning (default: /dev/ttyACM0 or /dev/ttyUSB0)"
    ;;
  *)
    err "Unknown mode: $MODE"
    echo "Run '$(basename "$0") --help' for usage"
    exit 1
    ;;
esac
