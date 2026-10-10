#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# common.sh — shared helpers for IoT Edge Gateway system tests.
#
# Source this file at the top of every test script:
#   . "$(dirname "${BASH_SOURCE[0]}")/common.sh"
#
# Expected environment (set by run_system_tests.sh, or exported before running
# a test directly):
#   RUN_MODE   flash   (default: flash)
#   MQTT_PORT  MQTT broker port  (default: 1883)
#   DEVICE_PORT  serial port for --flash mode (default: /dev/ttyUSB0)
#   IDF_PATH   path to ESP-IDF (auto-sourced if not set)

set -euo pipefail

# ---------------------------------------------------------------------------
# Paths
# ---------------------------------------------------------------------------

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

# Per-device credential directory.  Set DEVICE_SHORTNAME (or pass --device to
# run_system_tests.sh) to select a device; defaults to "default".
DEVICE_SHORTNAME="${DEVICE_SHORTNAME:-default}"
export DEVICE_SHORTNAME
DEVICE_CRED_DIR="${SCRIPT_DIR}/devices/${DEVICE_SHORTNAME}"
export DEVICE_CRED_DIR

# Load per-device hardware config (flash layout, partition addresses, etc.).
# shellcheck source=/dev/null
[ -f "${DEVICE_CRED_DIR}/.device_config" ] && . "${DEVICE_CRED_DIR}/.device_config"
# Defaults for 4 MB flash layout.
TFLITE_MODEL_PARTITION_OFFSET="${TFLITE_MODEL_PARTITION_OFFSET:-0x3C0000}"
TFLITE_MODEL_PARTITION_SIZE="${TFLITE_MODEL_PARTITION_SIZE:-0x40000}"
export TFLITE_MODEL_PARTITION_OFFSET TFLITE_MODEL_PARTITION_SIZE

# _cred <name> — resolve a per-device credential dotfile path.
_cred() { printf '%s/.%s\n' "$DEVICE_CRED_DIR" "$1"; }

# Source shared runner helpers (append_wifi_to_csv, etc.)
# shellcheck source=../common_runner.sh
. "$REPO_ROOT/tests/common_runner.sh"
SYSTEST_BUILD="${SYSTEST_BUILD:-${REPO_ROOT}/system_test/build}"
SYSTEST_CONFIGS="${SCRIPT_DIR}/configs"

# Temporary directory for per-test artefacts (NVS images, serial logs, etc.)
SYSTEST_TMP="${REPO_ROOT}/.systest_tmp"
mkdir -p "$SYSTEST_TMP"

SERIAL_LOG="${SYSTEST_TMP}/serial.log"

# ---------------------------------------------------------------------------
# Defaults
# ---------------------------------------------------------------------------

RUN_MODE="${RUN_MODE:-flash}"
DEVICE_PORT="${DEVICE_PORT:-/dev/ttyUSB0}"
HTTP_SERVER_PORT="${HTTP_SERVER_PORT:-8080}"
TCP_LISTENER_PORT="${TCP_LISTENER_PORT:-9001}"

# MQTT_RESULT_TIMEOUT — wall-clock seconds to wait for a single egress message.
# Individual tests can override by passing explicit seconds to
# mqtt_subscribe_bg/mqtt_wait_result.
MQTT_RESULT_TIMEOUT="${MQTT_RESULT_TIMEOUT:-30}"

# MQTT_NEGATIVE_TIMEOUT — wall-clock seconds used by "should NOT arrive" checks.
# Needs to be long enough for the device to have processed and rejected a message,
# but much shorter than MQTT_RESULT_TIMEOUT so tests don't stall unnecessarily.
# 1/5 of MQTT_RESULT_TIMEOUT, minimum 6 s.
MQTT_NEGATIVE_TIMEOUT=$(( MQTT_RESULT_TIMEOUT / 5 ))
[ "$MQTT_NEGATIVE_TIMEOUT" -lt 6 ] && MQTT_NEGATIVE_TIMEOUT=6

# MQTT broker configuration.
#
# A local Mosquitto broker is started so tests are deterministic and don't
# depend on internet connectivity.
#
# Override any of these with environment variables before running a test.
MQTT_PORT="${MQTT_PORT:-1883}"

# Auto-detect LAN IP for HTTP/TCP services and local broker.
# Portable: prefers env var, then scripts/detect_host_ip.sh (macOS + Linux).
if [ -z "${HOST_IP:-}" ]; then
    # shellcheck source=../scripts/detect_host_ip.sh
    . "$REPO_ROOT/scripts/detect_host_ip.sh"
    detect_host_ip
fi
MQTT_HOST="${MQTT_HOST:-${HOST_IP}}"

DEVICE_BROKER_URL="${DEVICE_BROKER_URL:-mqtt://${MQTT_HOST}:${MQTT_PORT}}"

# PIDs for cleanup
DEVICE_PID=""
MOSQUITTO_PID=""
HTTP_SERVER_PID=""
TCP_LISTENER_PID=""
MQTT_SUB_PID=""

# ---------------------------------------------------------------------------
# Colour helpers
# ---------------------------------------------------------------------------

_RED='\033[0;31m'
_GRN='\033[0;32m'
_YLW='\033[0;33m'
_CYN='\033[0;36m'
_RST='\033[0m'

log_info()  { printf "${_CYN}[INFO]${_RST} %s\n" "$*" >&2; }
log_warn()  { printf "${_YLW}[WARN]${_RST} %s\n" "$*" >&2; }
log_error() { printf "${_RED}[ERR ]${_RST} %s\n" "$*" >&2; }
log_debug() { [ "${DEBUG:-0}" != "0" ] && printf "[DBG ] %s\n" "$*" >&2 || true; }

# Enable bash tracing when DEBUG=2 (very verbose).
if [ "${DEBUG:-0}" = "2" ]; then
    set -x
fi

# ---------------------------------------------------------------------------
# ESP-IDF environment
# ---------------------------------------------------------------------------

ensure_idf() {
    # If IDF_PATH is already set we're done.
    if [ -n "${IDF_PATH:-}" ]; then
        return 0
    fi
    # If nvs_partition_gen.py is available via the pip package
    # (esp-idf-nvs-partition-gen) we don't need a full IDF installation.
    # This is the normal path inside the Docker runner container.
    if command -v nvs_partition_gen.py &>/dev/null || \
       python3 -m esp_idf_nvs_partition_gen --help &>/dev/null 2>&1; then
        return 0
    fi
    # Fall back to a local IDF installation.
    for candidate in \
        "$HOME/.espressif/esp-idf" \
        "$HOME/.espressif/v5.5.3/esp-idf" \
        "$HOME/.espressif/v5.4/esp-idf" \
        "$HOME/.espressif/v5.3/esp-idf" \
        "$REPO_ROOT/../esp-idf"; do
        if [ -f "$candidate/export.sh" ]; then
            log_info "Sourcing ESP-IDF from $candidate"
            # shellcheck source=/dev/null
            . "$candidate/export.sh" >/dev/null 2>&1
            return 0
        fi
    done
    log_error "IDF_PATH not set and nvs_partition_gen.py not found."
    log_error "Install with: pip3 install esp-idf-nvs-partition-gen"
    exit 1
}

# _find_nvs_gen — print the command/invocation to run nvs_partition_gen.
# Returns 0 with the command string, 1 if not found.
_find_nvs_gen() {
    if command -v nvs_partition_gen.py &>/dev/null; then
        echo "nvs_partition_gen.py"
        return 0
    fi
    if python3 -m esp_idf_nvs_partition_gen --help &>/dev/null 2>&1; then
        echo "python3 -m esp_idf_nvs_partition_gen"
        return 0
    fi
    if [ -n "${IDF_PATH:-}" ] && [ -f "${IDF_PATH}/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py" ]; then
        echo "python3 ${IDF_PATH}/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py"
        return 0
    fi
    return 1
}

# ---------------------------------------------------------------------------
# MQTT broker
# ---------------------------------------------------------------------------
# A local Mosquitto instance is started for deterministic, internet-independent
# tests.

MOSQUITTO_PID=""

start_mqtt_broker() {
    # Bind to 0.0.0.0 so both the host and the Wi-Fi device can reach the broker.
    local bind_addr="0.0.0.0"
    log_info "Starting local Mosquitto on ${bind_addr}:${MQTT_PORT}..."
    local mqtt_conf="${SYSTEST_TMP}/mosquitto.conf"
    cat > "$mqtt_conf" <<MQCONF
listener ${MQTT_PORT} ${bind_addr}
allow_anonymous true
log_dest file ${SYSTEST_TMP}/mosquitto.log
MQCONF
    mosquitto -c "$mqtt_conf" -d
    # mosquitto -d daemonises itself; find its PID.
    MOSQUITTO_PID=$(pgrep -n -f "mosquitto -c $mqtt_conf" || true)
    if [ -z "$MOSQUITTO_PID" ]; then
        log_error "Failed to start Mosquitto. Log:"
        cat "${SYSTEST_TMP}/mosquitto.log" >&2 || true
        exit 1
    fi
    # Wait for the listener to be ready.
    # Use 127.0.0.1 for the local readiness check — MQTT_HOST may be the host's
    # LAN IP which is unreachable via hairpin NAT inside a Docker bridge container.
    local mwait=0
    while [ "$mwait" -lt 10 ]; do
        if nc -z 127.0.0.1 "$MQTT_PORT" 2>/dev/null; then
            log_info "Mosquitto ready (pid $MOSQUITTO_PID)"
            return 0
        fi
        sleep 0.5
        mwait=$((mwait + 1))
    done
    log_error "Mosquitto did not start listening on ${MQTT_HOST}:${MQTT_PORT}"
    exit 1
}

stop_mqtt_broker() {
    if [ -n "$MOSQUITTO_PID" ] && kill -0 "$MOSQUITTO_PID" 2>/dev/null; then
        kill "$MOSQUITTO_PID" 2>/dev/null || true
        wait "$MOSQUITTO_PID" 2>/dev/null || true
        MOSQUITTO_PID=""
        log_info "Mosquitto stopped"
    fi
}

# ---------------------------------------------------------------------------
# MQTT broker with username/password auth
# ---------------------------------------------------------------------------

MOSQUITTO_AUTH_PID=""

# start_mqtt_broker_with_auth <username> <password>
# Starts Mosquitto requiring username/password on MQTT_PORT.
start_mqtt_broker_with_auth() {
    local username="$1"
    local password="$2"
    local bind_addr="0.0.0.0"
    log_info "Starting Mosquitto with auth (user=$username) on ${bind_addr}:${MQTT_PORT}..."

    local pw_file="${SYSTEST_TMP}/mosquitto_passwd"
    mosquitto_passwd -b -c "$pw_file" "$username" "$password"
    chmod 644 "$pw_file"  # mosquitto drops to system user; file must be world-readable

    local mqtt_conf="${SYSTEST_TMP}/mosquitto.conf"
    cat > "$mqtt_conf" <<MQCONF
listener ${MQTT_PORT} ${bind_addr}
allow_anonymous false
password_file ${pw_file}
log_dest file ${SYSTEST_TMP}/mosquitto.log
MQCONF
    mosquitto -c "$mqtt_conf" -d
    MOSQUITTO_PID=$(pgrep -n -f "mosquitto -c $mqtt_conf" || true)
    if [ -z "$MOSQUITTO_PID" ]; then
        log_error "Failed to start Mosquitto with auth. Log:"
        cat "${SYSTEST_TMP}/mosquitto.log" >&2 || true
        exit 1
    fi
    local mwait=0
    while [ "$mwait" -lt 10 ]; do
        if nc -z 127.0.0.1 "$MQTT_PORT" 2>/dev/null; then
            log_info "Mosquitto with auth ready (pid $MOSQUITTO_PID)"
            return 0
        fi
        sleep 0.5
        mwait=$((mwait + 1))
    done
    log_error "Mosquitto did not start listening on ${MQTT_HOST}:${MQTT_PORT}"
    exit 1
}

# ---------------------------------------------------------------------------
# MQTT broker with TLS (and optional mTLS)
# ---------------------------------------------------------------------------

MQTTS_PORT="${MQTTS_PORT:-8883}"

# start_mqtt_broker_with_tls [require_client_cert]
# Starts Mosquitto with TLS on MQTTS_PORT.
# Calls gen_mock_certs() first to ensure certs exist.
# Pass "true" as first arg to require client certificate (mTLS).
start_mqtt_broker_with_tls() {
    local require_client_cert="${1:-false}"
    local bind_addr="0.0.0.0"
    local certs_dir="${SYSTEST_TMP}/certs"

    gen_mock_certs

    log_info "Starting Mosquitto with TLS on ${bind_addr}:${MQTTS_PORT} (mTLS=$require_client_cert)..."
    local mqtt_conf="${SYSTEST_TMP}/mosquitto.conf"
    cat > "$mqtt_conf" <<MQCONF
listener ${MQTTS_PORT} ${bind_addr}
allow_anonymous true
cafile ${certs_dir}/mock_ca.crt
certfile ${certs_dir}/mock_server.crt
keyfile ${certs_dir}/mock_server.key
log_dest file ${SYSTEST_TMP}/mosquitto.log
MQCONF
    if [ "$require_client_cert" = "true" ]; then
        echo "require_certificate true" >> "$mqtt_conf"
    fi
    # mosquitto drops to system user after daemonize; key must be world-readable
    chmod 644 "${certs_dir}/mock_server.key" 2>/dev/null || true
    mosquitto -c "$mqtt_conf" -d
    MOSQUITTO_PID=$(pgrep -n -f "mosquitto -c $mqtt_conf" || true)
    if [ -z "$MOSQUITTO_PID" ]; then
        log_error "Failed to start Mosquitto with TLS. Log:"
        cat "${SYSTEST_TMP}/mosquitto.log" >&2 || true
        exit 1
    fi
    local mwait=0
    while [ "$mwait" -lt 10 ]; do
        if nc -z 127.0.0.1 "$MQTTS_PORT" 2>/dev/null; then
            log_info "Mosquitto TLS ready (pid $MOSQUITTO_PID)"
            return 0
        fi
        sleep 0.5
        mwait=$((mwait + 1))
    done
    log_error "Mosquitto did not start listening on ${MQTT_HOST}:${MQTTS_PORT}"
    exit 1
}

# ---------------------------------------------------------------------------
# HTTP auth server (for http_pull auth tests)
# ---------------------------------------------------------------------------

HTTP_AUTH_SERVER_PID=""

# start_http_auth_server <port> <expected_auth> [response_body] [-- extra_args...]
# Starts a Python HTTP GET server that requires matching Authorization header.
# Returns 200 with response_body when auth matches, 401 otherwise.
# Extra args after the first 3 are passed through to the Python script
# (e.g. --certfile FILE --keyfile FILE for TLS).
start_http_auth_server() {
    local port="$1"
    local expected_auth="$2"
    local response_body="${3:-{\"value\":0}}"
    shift 3 2>/dev/null || shift $#
    log_info "Starting HTTP auth server on port $port..."
    python3 "${SCRIPT_DIR}/http_auth_server.py" "$port" "$expected_auth" "$response_body" "$@" \
        >"${SYSTEST_TMP}/http_auth_server_${port}.log" 2>&1 &
    HTTP_AUTH_SERVER_PID=$!
    echo "$HTTP_AUTH_SERVER_PID" > "${SYSTEST_TMP}/http_auth_server_${port}.pid"
    sleep 1
    if ! kill -0 "$HTTP_AUTH_SERVER_PID" 2>/dev/null; then
        log_error "Failed to start HTTP auth server on port $port"
        exit 1
    fi
    log_info "HTTP auth server started (pid $HTTP_AUTH_SERVER_PID)"
}

stop_http_auth_server() {
    for pidfile in "${SYSTEST_TMP}"/http_auth_server_*.pid; do
        [ -f "$pidfile" ] || continue
        local pid
        pid=$(cat "$pidfile")
        if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
            kill "$pid" 2>/dev/null || true
            wait "$pid" 2>/dev/null || true
            log_info "HTTP auth server (pid $pid) stopped"
        fi
        rm -f "$pidfile"
    done
}

# ---------------------------------------------------------------------------
# HTTP server (for ST018 http_pull ingress)
# ---------------------------------------------------------------------------

# start_http_server <dir> [port]
# Serves files from <dir> over HTTP. Creates the directory if it doesn't exist.
start_http_server() {
    local serve_dir="${1:-${SYSTEST_TMP}/http_root}"
    local port="${2:-$HTTP_SERVER_PORT}"
    mkdir -p "$serve_dir"
    log_info "Starting Python HTTP server at $serve_dir on port $port..."
    python3 -m http.server --directory "$serve_dir" "$port" \
        >"${SYSTEST_TMP}/http_server.log" 2>&1 &
    HTTP_SERVER_PID=$!
    sleep 1
    if ! kill -0 "$HTTP_SERVER_PID" 2>/dev/null; then
        log_error "Failed to start HTTP server on port $port"
        exit 1
    fi
    log_info "HTTP server started (pid $HTTP_SERVER_PID)"
}

stop_http_server() {
    if [ -n "$HTTP_SERVER_PID" ] && kill -0 "$HTTP_SERVER_PID" 2>/dev/null; then
        kill "$HTTP_SERVER_PID" 2>/dev/null || true
        wait "$HTTP_SERVER_PID" 2>/dev/null || true
        HTTP_SERVER_PID=""
        log_info "HTTP server stopped"
    fi
}

# ---------------------------------------------------------------------------
# TCP listener (for ST019 tcp_send egress)
# ---------------------------------------------------------------------------

# start_tcp_listener [port]
# Listens on <port>, writes all received data to ${SYSTEST_TMP}/tcp_recv.txt
start_tcp_listener() {
    local port="${1:-$TCP_LISTENER_PORT}"
    local recv_file="${SYSTEST_TMP}/tcp_recv.txt"
    local pidfile="${SYSTEST_TMP}/tcp_listener_${port}.pid"
    : > "$recv_file"
    if ! command -v socat >/dev/null 2>&1; then
        log_error "socat not found. Install: sudo apt install socat"
        exit 1
    fi
    # Kill any stale listener from a previous run that wasn't cleaned up
    # (e.g. runner killed with Ctrl+C before teardown could fire).
    if [ -f "$pidfile" ]; then
        local old_pid
        old_pid=$(cat "$pidfile")
        if kill -0 "$old_pid" 2>/dev/null; then
            log_debug "Killing stale TCP listener pid $old_pid on port $port"
            kill "$old_pid" 2>/dev/null || true
            wait "$old_pid" 2>/dev/null || true
            sleep 0.5
        fi
        rm -f "$pidfile"
    fi
    log_info "Starting TCP listener on port $port..."
    socat -u TCP-LISTEN:"$port",reuseaddr,fork OPEN:"$recv_file",creat,append \
        >"${SYSTEST_TMP}/socat.log" 2>&1 &
    TCP_LISTENER_PID=$!
    echo "$TCP_LISTENER_PID" > "$pidfile"
    sleep 1
    if ! kill -0 "$TCP_LISTENER_PID" 2>/dev/null; then
        log_error "Failed to start TCP listener on port $port"
        exit 1
    fi
    log_info "TCP listener started (pid $TCP_LISTENER_PID)"
    echo "$recv_file"
}

stop_tcp_listener() {
    if [ -n "$TCP_LISTENER_PID" ] && kill -0 "$TCP_LISTENER_PID" 2>/dev/null; then
        kill "$TCP_LISTENER_PID" 2>/dev/null || true
        wait "$TCP_LISTENER_PID" 2>/dev/null || true
        TCP_LISTENER_PID=""
        log_info "TCP listener stopped"
    fi
    # Also clean up via PID files in case the variable was lost
    for pidfile in "${SYSTEST_TMP}"/tcp_listener_*.pid; do
        [ -f "$pidfile" ] || continue
        local pid
        pid=$(cat "$pidfile")
        if kill -0 "$pid" 2>/dev/null; then
            kill "$pid" 2>/dev/null || true
            wait "$pid" 2>/dev/null || true
        fi
        rm -f "$pidfile"
    done
}

# ---------------------------------------------------------------------------
# HTTP POST receiver (for ST036-ST040 egress tests)
# ---------------------------------------------------------------------------

# start_http_post_receiver <port> [extra_args...]
# Starts the Python HTTP POST receiver on <port>, writes received body to
# ${SYSTEST_TMP}/http_post_body_<port>.txt and headers to .headers companion.
# Prints the path to the body file.
# Extra args are passed through to the Python script
# (e.g. --certfile FILE --keyfile FILE --cafile FILE for TLS/mTLS).
start_http_post_receiver() {
    local port="${1:-8090}"
    shift || true
    local body_file="${SYSTEST_TMP}/http_post_body_${port}.txt"
    log_info "Starting HTTP POST receiver on port $port..."
    python3 "${SCRIPT_DIR}/http_post_receiver.py" "$port" "$body_file" --keep-running "$@" \
        >"${SYSTEST_TMP}/http_post_receiver_${port}.log" 2>&1 &
    local pid=$!
    echo "$pid" > "${SYSTEST_TMP}/http_post_receiver_${port}.pid"
    sleep 1
    if ! kill -0 "$pid" 2>/dev/null; then
        log_error "Failed to start HTTP POST receiver on port $port"
        exit 1
    fi
    log_info "HTTP POST receiver started (pid $pid)"
    echo "$body_file"
}

stop_http_post_receiver() {
    for pidfile in "${SYSTEST_TMP}"/http_post_receiver_*.pid; do
        [ -f "$pidfile" ] || continue
        local pid
        pid=$(cat "$pidfile")
        if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
            kill "$pid" 2>/dev/null || true
            wait "$pid" 2>/dev/null || true
            log_info "HTTP POST receiver (pid $pid) stopped"
        fi
        rm -f "$pidfile"
    done
}

# ---------------------------------------------------------------------------
# Cloud mock server helpers
# ---------------------------------------------------------------------------

AWS_MOCK_PORT="${AWS_MOCK_PORT:-8443}"
AZURE_MOCK_PORT="${AZURE_MOCK_PORT:-8444}"
GCP_MOCK_PORT="${GCP_MOCK_PORT:-8445}"
AWS_MOCK_PID=""
AZURE_MOCK_PID=""
GCP_MOCK_PID=""

# gen_mock_certs
# Generates a self-signed EC P-256 CA and server cert with IP SAN = HOST_IP
# in ${SYSTEST_TMP}/certs/. Also generates a mock device cert/key pair.
# Cached: regenerates only if HOST_IP changes.
gen_mock_certs() {
    local certs_dir="${SYSTEST_TMP}/certs"
    local last_ip_file="${certs_dir}/.last_host_ip"

    local persistent_ca_crt="${SCRIPT_DIR}/.mock_ca.crt"
    if [ -d "$certs_dir" ] && [ -f "${certs_dir}/mock_ca.crt" ] && \
       [ -f "$last_ip_file" ] && [ "$(cat "$last_ip_file")" = "$HOST_IP" ] && \
       [ ! "$persistent_ca_crt" -nt "${certs_dir}/mock_ca.crt" ]; then
        log_debug "Mock certs already generated for $HOST_IP, reusing"
        chmod 644 "${certs_dir}/mock_server.key" 2>/dev/null || true
        return 0
    fi

    mkdir -p "$certs_dir"
    log_info "Generating mock TLS certs for HOST_IP=$HOST_IP..."

    # CA key and self-signed cert — reuse persistent CA if available.
    # gen_slot8_cert.sh signs the ATECC slot 8 device cert with this CA,
    # so mock servers must use the same CA to verify client certs.
    local persistent_ca_key="${SCRIPT_DIR}/.mock_ca.key"
    local persistent_ca_crt="${SCRIPT_DIR}/.mock_ca.crt"
    if [ -f "$persistent_ca_key" ] && [ -f "$persistent_ca_crt" ]; then
        log_info "Reusing persistent mock CA from ${persistent_ca_key}"
        cp "$persistent_ca_key" "${certs_dir}/mock_ca.key"
        cp "$persistent_ca_crt" "${certs_dir}/mock_ca.crt"
    else
        openssl ecparam -name prime256v1 -genkey -noout -out "${certs_dir}/mock_ca.key" 2>/dev/null
        openssl req -new -x509 -key "${certs_dir}/mock_ca.key" \
            -out "${certs_dir}/mock_ca.crt" \
            -days 3650 -subj "/CN=MockCloudCA" \
            -addext "basicConstraints=critical,CA:TRUE" 2>/dev/null
        # Save as persistent for future runs
        cp "${certs_dir}/mock_ca.key" "$persistent_ca_key"
        cp "${certs_dir}/mock_ca.crt" "$persistent_ca_crt"
        log_info "Saved persistent mock CA to ${persistent_ca_key}"
    fi

    # Server key and cert with IP SAN
    openssl ecparam -name prime256v1 -genkey -noout -out "${certs_dir}/mock_server.key" 2>/dev/null
    openssl req -new -key "${certs_dir}/mock_server.key" \
        -out "${certs_dir}/mock_server.csr" \
        -subj "/CN=${HOST_IP}" 2>/dev/null
    openssl x509 -req -in "${certs_dir}/mock_server.csr" \
        -CA "${certs_dir}/mock_ca.crt" -CAkey "${certs_dir}/mock_ca.key" \
        -CAcreateserial -out "${certs_dir}/mock_server.crt" -days 365 \
        -extfile <(printf "subjectAltName=IP:%s\n" "$HOST_IP") 2>/dev/null

    # Device cert/key (for GCP config-PEM path)
    openssl ecparam -name prime256v1 -genkey -noout -out "${certs_dir}/mock_device.key" 2>/dev/null
    openssl req -new -key "${certs_dir}/mock_device.key" \
        -out "${certs_dir}/mock_device.csr" -subj "/CN=test-device" 2>/dev/null
    openssl x509 -req -in "${certs_dir}/mock_device.csr" \
        -CA "${certs_dir}/mock_ca.crt" -CAkey "${certs_dir}/mock_ca.key" \
        -CAcreateserial -out "${certs_dir}/mock_device.crt" -days 365 2>/dev/null

    # mosquitto drops to system user after daemonize; server key must be world-readable
    chmod 644 "${certs_dir}/mock_server.key" 2>/dev/null || true
    echo "$HOST_IP" > "$last_ip_file"
    log_info "Mock certs generated in $certs_dir"
}

# _wait_port_open <host> <port> [timeout_s]
_wait_port_open() {
    local host="$1" port="$2" timeout="${3:-10}"
    local elapsed=0
    while [ "$elapsed" -lt "$timeout" ]; do
        if nc -z -w 2 "$host" "$port" 2>/dev/null; then return 0; fi
        sleep 1
        elapsed=$((elapsed + 1))
    done
    return 1
}

# _kill_port_holder <port>
# Kills any process listening on a given TCP port (cleans up lingering servers).
_kill_port_holder() {
    local port="$1"
    local pids
    pids=$(lsof -ti "tcp:$port" 2>/dev/null || true)
    if [ -n "$pids" ]; then
        log_warn "Killing lingering process(es) on port $port: $pids"
        echo "$pids" | xargs kill 2>/dev/null || true
        sleep 1
        # Force-kill anything still there
        pids=$(lsof -ti "tcp:$port" 2>/dev/null || true)
        if [ -n "$pids" ]; then
            echo "$pids" | xargs kill -9 2>/dev/null || true
            sleep 0.5
        fi
    fi
}

# _escape_pem_for_json <file>
# Reads a PEM file and outputs its content with newlines replaced by literal \n
# for embedding in a JSON string value.
_escape_pem_for_json() {
    awk '{printf "%s\\n", $0}' "$1"
}

# start_aws_mock [require_client_cert] [extra_args...]
# Starts the AWS IoT mock HTTPS server. Returns the body_file path.
start_aws_mock() {
    local require_client_cert="${1:-false}"
    shift || true
    _kill_port_holder "$AWS_MOCK_PORT"
    gen_mock_certs
    local body_file="${SYSTEST_TMP}/aws_mock_body.bin"
    : > "$body_file"
    log_info "Starting AWS IoT mock on port ${AWS_MOCK_PORT}..."
    local args=(
        aws
        --port "$AWS_MOCK_PORT"
        --cert "${SYSTEST_TMP}/certs/mock_server.crt"
        --key  "${SYSTEST_TMP}/certs/mock_server.key"
        --body-file "$body_file"
        --keep-running
    )
    if [ "$require_client_cert" = "true" ]; then
        args+=(--require-client-cert --client-ca "${SYSTEST_TMP}/certs/mock_ca.crt")
    fi
    args+=("$@")
    python3 "${SCRIPT_DIR}/cloud_mock_server.py" "${args[@]}" \
        >"${SYSTEST_TMP}/aws_mock.log" 2>&1 &
    AWS_MOCK_PID=$!
    echo "$AWS_MOCK_PID" > "${SYSTEST_TMP}/aws_mock.pid"
    _wait_port_open "$HOST_IP" "$AWS_MOCK_PORT" 10 \
        || { log_error "AWS mock did not start"; return 1; }
    log_info "AWS IoT mock ready (pid $AWS_MOCK_PID)"
    echo "$body_file"
}

stop_aws_mock() {
    if [ -n "${AWS_MOCK_PID:-}" ] && kill -0 "$AWS_MOCK_PID" 2>/dev/null; then
        kill "$AWS_MOCK_PID" 2>/dev/null || true
        wait "$AWS_MOCK_PID" 2>/dev/null || true
        AWS_MOCK_PID=""
    fi
    rm -f "${SYSTEST_TMP}/aws_mock.pid"
}

# start_azure_mock
# Starts the Azure IoT Hub mock HTTPS server. Returns the body_file path.
start_azure_mock() {
    _kill_port_holder "$AZURE_MOCK_PORT"
    gen_mock_certs
    local body_file="${SYSTEST_TMP}/azure_mock_body.bin"
    : > "$body_file"
    local sas_args=()
    if [ -f "$(_cred azure_slot1_key)" ]; then
        sas_args=(--sas-key-file "$(_cred azure_slot1_key)")
    fi
    log_info "Starting Azure IoT Hub mock on port ${AZURE_MOCK_PORT}..."
    python3 "${SCRIPT_DIR}/cloud_mock_server.py" \
        azure \
        --port "$AZURE_MOCK_PORT" \
        --cert "${SYSTEST_TMP}/certs/mock_server.crt" \
        --key  "${SYSTEST_TMP}/certs/mock_server.key" \
        --body-file "$body_file" \
        --keep-running \
        "${sas_args[@]}" \
        >"${SYSTEST_TMP}/azure_mock.log" 2>&1 &
    AZURE_MOCK_PID=$!
    echo "$AZURE_MOCK_PID" > "${SYSTEST_TMP}/azure_mock.pid"
    _wait_port_open "$HOST_IP" "$AZURE_MOCK_PORT" 10 \
        || { log_error "Azure mock did not start"; return 1; }
    log_info "Azure IoT Hub mock ready (pid $AZURE_MOCK_PID)"
    echo "$body_file"
}

stop_azure_mock() {
    if [ -n "${AZURE_MOCK_PID:-}" ] && kill -0 "$AZURE_MOCK_PID" 2>/dev/null; then
        kill "$AZURE_MOCK_PID" 2>/dev/null || true
        wait "$AZURE_MOCK_PID" 2>/dev/null || true
        AZURE_MOCK_PID=""
    fi
    rm -f "${SYSTEST_TMP}/azure_mock.pid"
}

# start_gcp_mock
# Starts the GCP WIF mock HTTPS server. Returns the body_file path.
start_gcp_mock() {
    _kill_port_holder "$GCP_MOCK_PORT"
    gen_mock_certs
    local body_file="${SYSTEST_TMP}/gcp_mock_body.bin"
    : > "$body_file"
    log_info "Starting GCP WIF mock on port ${GCP_MOCK_PORT}..."
    python3 "${SCRIPT_DIR}/cloud_mock_server.py" \
        gcp \
        --port "$GCP_MOCK_PORT" \
        --cert "${SYSTEST_TMP}/certs/mock_server.crt" \
        --key  "${SYSTEST_TMP}/certs/mock_server.key" \
        --body-file "$body_file" \
        --keep-running \
        >"${SYSTEST_TMP}/gcp_mock.log" 2>&1 &
    GCP_MOCK_PID=$!
    echo "$GCP_MOCK_PID" > "${SYSTEST_TMP}/gcp_mock.pid"
    _wait_port_open "$HOST_IP" "$GCP_MOCK_PORT" 10 \
        || { log_error "GCP mock did not start"; return 1; }
    log_info "GCP WIF mock ready (pid $GCP_MOCK_PID)"
    echo "$body_file"
}

stop_gcp_mock() {
    if [ -n "${GCP_MOCK_PID:-}" ] && kill -0 "$GCP_MOCK_PID" 2>/dev/null; then
        kill "$GCP_MOCK_PID" 2>/dev/null || true
        wait "$GCP_MOCK_PID" 2>/dev/null || true
        GCP_MOCK_PID=""
    fi
    rm -f "${SYSTEST_TMP}/gcp_mock.pid"
}

# ---------------------------------------------------------------------------
# NVS partition image generation
# ---------------------------------------------------------------------------

# gen_nvs_image <config.json>
# Generates a 24 KB NVS partition image containing the scenario JSON under the
# cfg_user namespace. Prints the path to the generated .bin file.
#
# Uses nvs_partition_gen.py from ESP-IDF; ensure_idf must have been called first.
gen_nvs_image() {
    local config_json
    # Portable realpath: resolve to absolute path on macOS and Linux
    if command -v realpath &>/dev/null; then
        config_json="$(realpath "$1")"
    elif command -v grealpath &>/dev/null; then
        config_json="$(grealpath "$1")"
    else
        config_json="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
    fi
    local nvs_bin="${SYSTEST_TMP}/test_nvs.bin"
    local csv_file="${SYSTEST_TMP}/nvs_gen.csv"

    log_debug "gen_nvs_image: config=$config_json mode=$RUN_MODE"

    # Find nvs_partition_gen: pip standalone or IDF fallback
    local nvs_gen
    nvs_gen="$(_find_nvs_gen)" || {
        log_error "nvs_partition_gen.py not found."
        log_error "Install with: pip3 install esp-idf-nvs-partition-gen"
        exit 1
    }

    # Substitute placeholder addresses and secrets in the config JSON.
    # - 10.0.0.1 → HOST_IP for HTTP/TCP service addresses (ST018, ST019).
    # - broker.emqx.io → MQTT_HOST for local broker.
    # - __PSK_HEX__ → ATECC slot 4 key for production auth tests (ST032-ST034).
    local psk_hex=""
    if [ -f "$(_cred psk_key)" ]; then
        psk_hex=$(tr -d '[:space:]' < "$(_cred psk_key)")
    fi

    # Cloud egress test placeholders: PEM certs/keys escaped for JSON strings.
    local mock_ca_pem_esc="" mock_device_key_esc="" mock_device_cert_esc=""
    local atecc_device_key_esc=""
    if [ -f "${SYSTEST_TMP}/certs/mock_ca.crt" ]; then
        mock_ca_pem_esc=$(_escape_pem_for_json "${SYSTEST_TMP}/certs/mock_ca.crt")
    fi
    if [ -f "${SYSTEST_TMP}/certs/mock_device.key" ]; then
        mock_device_key_esc=$(_escape_pem_for_json "${SYSTEST_TMP}/certs/mock_device.key")
    fi
    if [ -f "${SYSTEST_TMP}/certs/mock_device.crt" ]; then
        mock_device_cert_esc=$(_escape_pem_for_json "${SYSTEST_TMP}/certs/mock_device.crt")
    fi
    if [ -f "$(_cred atecc_device_key)" ]; then
        atecc_device_key_esc=$(_escape_pem_for_json "$(_cred atecc_device_key)")
    fi

    # Replace placeholder IPs and the public MQTT broker with the local
    # HOST_IP / MQTT_HOST so the device connects locally.
    # Also substitute cloud egress test PEM placeholders.
    local resolved_json="${SYSTEST_TMP}/nvs_config_resolved.json"
    sed -e "s|10\.0\.0\.1|${HOST_IP}|g" \
        -e "s|broker\.emqx\.io|${MQTT_HOST}|g" \
        -e "s|__PSK_HEX__|${psk_hex}|g" \
        -e "s|__MOCK_CA_PEM__|${mock_ca_pem_esc}|g" \
        -e "s|__MOCK_DEVICE_KEY__|${mock_device_key_esc}|g" \
        -e "s|__MOCK_DEVICE_CERT__|${mock_device_cert_esc}|g" \
        -e "s|__ATECC_DEVICE_KEY__|${atecc_device_key_esc}|g" \
        -e "s|__WG_CLIENT_PRIVKEY__|${WG_CLIENT_PRIVKEY:-}|g" \
        -e "s|__WG_SERVER_PUBKEY__|${WG_SERVER_PUBKEY:-}|g" \
        -e "s|__WG_SERVER_ENDPOINT__|${WG_SERVER_ENDPOINT:-}|g" \
        -e "s|__INFLUXDB_TOKEN__|${INFLUXDB_TOKEN:-}|g" \
        "$config_json" > "$resolved_json"
    log_debug "gen_nvs_image: resolved config → $resolved_json"
    if [ "${DEBUG:-0}" != "0" ]; then
        log_debug "gen_nvs_image: resolved JSON content:"
        cat "$resolved_json" >&2
    fi

    # Build CSV for nvs_partition_gen.py.
    # cfg_user namespace, config_0 = blob from JSON file, config__n = chunk count.
    cat > "$csv_file" <<ENDCSV
key,type,encoding,value
cfg_user,namespace,,
config_0,file,binary,${resolved_json}
config__n,data,u8,1
ENDCSV

    # Append WiFi credentials if .wifi_credentials exists
    append_wifi_to_csv "$csv_file"

    # Redirect generator output to a log file so that only the path is captured
    # by callers using command substitution (nvs_bin=$(gen_nvs_image ...)).
    # nvs_gen may be "python3 -m ..." or a path; use eval to handle both forms
    eval "$nvs_gen generate '$csv_file' '$nvs_bin' 24576" \
        >"${SYSTEST_TMP}/nvs_gen.log" 2>&1 || {
        log_error "nvs_partition_gen.py failed. Log:"
        cat "${SYSTEST_TMP}/nvs_gen.log" >&2
        return 1
    }
    echo "$nvs_bin"
}

# ---------------------------------------------------------------------------
# Firmware management — real device
# ---------------------------------------------------------------------------

# flash_nvs_partition <nvs_bin>
# Writes only the NVS partition (offset 0x9000) so the test config is applied
# without reflashing the full firmware.
flash_nvs_partition() {
    local nvs_bin="$1"
    log_info "Flashing NVS partition to $DEVICE_PORT..."
    if [ -n "${FLASH_AGENT_PORT:-}" ]; then
        # Delegate to the host flash agent (macOS Docker mode).
        # The NVS binary is sent as the request body; the agent writes it to a
        # temp file and runs esptool on the host.
        local agent_url="http://host.docker.internal:${FLASH_AGENT_PORT}/flash/nvs"
        if ! curl -sS --fail -X POST "$agent_url" \
                --data-binary @"$nvs_bin" >/dev/null; then
            log_error "flash_nvs_partition: flash agent returned an error"
            return 1
        fi
        sleep 1
        return 0
    fi
    esptool.py -p "$DEVICE_PORT" write_flash 0x9000 "$nvs_bin"
    # After flashing, esptool resets the device via RTS which momentarily
    # drops the USB-Serial/JTAG interface.  The port can take a few seconds
    # to re-enumerate (especially via VMware USB passthrough).  Wait for it.
    local wait_count=0
    while [ ! -r "$DEVICE_PORT" ] && [ "$wait_count" -lt 10 ]; do
        sleep 1
        wait_count=$(( wait_count + 1 ))
    done
    if [ "$wait_count" -gt 0 ]; then
        log_debug "Waited ${wait_count}s for $DEVICE_PORT to reappear"
    fi
    # Even after the device file reappears the USB-Serial/JTAG interface
    # may not be fully stable yet (CDC-ACM driver still initialising).
    sleep 1
}

start_device_monitor() {
    : > "$SERIAL_LOG"
    if [ -n "${FLASH_AGENT_PORT:-}" ]; then
        # Delegate to the host flash agent (macOS Docker mode).
        # The agent starts a pyserial monitor on the host, writing to SERIAL_LOG
        # which is shared with the container via the volume mount.
        log_info "Starting serial monitor via flash agent..."
        local agent_url="http://host.docker.internal:${FLASH_AGENT_PORT}/monitor/start"
        if ! curl -sS --fail -X POST "$agent_url" >/dev/null; then
            log_error "start_device_monitor: flash agent returned an error"
            return 1
        fi
        DEVICE_PID=""  # monitor runs on host; no local PID to track
        log_info "Device monitor started via host agent"
        return 0
    fi
    log_info "Opening serial monitor on $DEVICE_PORT..."
    # Use a lightweight serial reader instead of idf.py monitor.
    # idf.py monitor grabs stdin (requires TTY) and steals keyboard input,
    # making the terminal unusable after a test.  We only need the serial
    # output for log parsing, so a simple pyserial cat is sufficient.
    python3 -u -c "
import serial, sys, time
MAX_RETRIES = 5
RETRY_DELAY = 1
for attempt in range(MAX_RETRIES):
    try:
        s = serial.serial_for_url('$DEVICE_PORT', baudrate=115200, timeout=1)
        while True:
            line = s.readline()
            if line:
                sys.stdout.buffer.write(line)
                sys.stdout.buffer.flush()
    except (serial.SerialException, OSError) as e:
        if attempt < MAX_RETRIES - 1:
            print(f'serial monitor: {e}, retrying ({attempt+1}/{MAX_RETRIES})...', file=sys.stderr)
            time.sleep(RETRY_DELAY)
        else:
            print(f'serial monitor: {e}, giving up after {MAX_RETRIES} attempts', file=sys.stderr)
" > "$SERIAL_LOG" 2>/dev/null &
    DEVICE_PID=$!
    log_info "Device monitor started (pid $DEVICE_PID)"
}

stop_device_monitor() {
    if [ -n "${FLASH_AGENT_PORT:-}" ]; then
        curl -sS -X POST \
             "http://host.docker.internal:${FLASH_AGENT_PORT}/monitor/stop" \
             >/dev/null 2>&1 || true
        DEVICE_PID=""
        return
    fi
    if [ -n "$DEVICE_PID" ] && kill -0 "$DEVICE_PID" 2>/dev/null; then
        kill "$DEVICE_PID" 2>/dev/null || true
        wait "$DEVICE_PID" 2>/dev/null || true
        DEVICE_PID=""
    fi
}

# ---------------------------------------------------------------------------
# Unified firmware control
# ---------------------------------------------------------------------------

# start_firmware <nvs_bin> [model_partition_bin]
# Flashes the NVS partition and starts monitoring.
# If model_partition_bin is passed, the model partition is also flashed.
start_firmware() {
    local nvs_bin="$1"
    local model_bin="${2:-${SYSTEST_MODEL_PARTITION_BIN:-}}"
    log_debug "start_firmware: nvs=$nvs_bin model=${model_bin:-none}"
    flash_nvs_partition "$nvs_bin"
    # Flash model partition if provided (e.g. ST020 tinyml_inference).
    if [ -n "$model_bin" ] && [ -f "$model_bin" ]; then
        log_info "Flashing model partition to $DEVICE_PORT..."
        if [ -n "${FLASH_AGENT_PORT:-}" ]; then
            curl -sS --fail -X POST \
                 "http://host.docker.internal:${FLASH_AGENT_PORT}/flash/model" \
                 --data-binary @"$model_bin" >/dev/null || {
                log_error "start_firmware: model flash via agent failed"
                return 1
            }
            sleep 1
        else
            esptool.py -p "$DEVICE_PORT" write_flash "$TFLITE_MODEL_PARTITION_OFFSET" "$model_bin"
            local mwait=0
            while [ ! -r "$DEVICE_PORT" ] && [ "$mwait" -lt 10 ]; do
                sleep 1
                mwait=$(( mwait + 1 ))
            done
            if [ "$mwait" -gt 0 ]; then
                log_debug "Waited ${mwait}s for $DEVICE_PORT to reappear"
            fi
            sleep 1
        fi
    fi
    sleep 0.5  # allow bulk capacitor to charge before firmware enables Wi-Fi
    start_device_monitor
}

stop_firmware() {
    stop_device_monitor
}

# ---------------------------------------------------------------------------
# Serial log polling
# ---------------------------------------------------------------------------

# wait_serial <pattern> [timeout_sec]
# Waits up to <timeout_sec> seconds for <pattern> to appear in $SERIAL_LOG.
wait_serial() {
    local pattern="$1"
    local timeout="${2:-60}"
    local elapsed=0
    log_debug "wait_serial: pattern='$pattern' timeout=${timeout}s log=$SERIAL_LOG"
    while [ "$elapsed" -lt "$timeout" ]; do
        # When running inside a Docker bridge container on macOS, the serial log
        # is written by the host-side flash agent.  Bind mount propagation can be
        # slow, so fetch the log via the agent's HTTP /log endpoint instead.
        local log_content
        if [ -n "${FLASH_AGENT_PORT:-}" ]; then
            log_content=$(curl -sS \
                "http://host.docker.internal:${FLASH_AGENT_PORT}/log" 2>/dev/null || true)
        else
            log_content=$(cat "$SERIAL_LOG" 2>/dev/null || true)
        fi
        if echo "$log_content" | grep -qE "$pattern" 2>/dev/null; then
            log_debug "wait_serial: found '$pattern' after ${elapsed}s"
            return 0
        fi
        # Check that the firmware process is still alive
        local fw_pid="${DEVICE_PID:-}"
        if [ -n "$fw_pid" ] && ! kill -0 "$fw_pid" 2>/dev/null; then
            log_error "Firmware process exited early (looking for: $pattern)"
            local _fw_dump
            if [ -n "${FLASH_AGENT_PORT:-}" ]; then
                _fw_dump=$(curl -sS "http://host.docker.internal:${FLASH_AGENT_PORT}/log" 2>/dev/null || true)
            else
                _fw_dump=$(cat "$SERIAL_LOG" 2>/dev/null || true)
            fi
            if [ -n "$_fw_dump" ]; then
                log_error "--- serial.log (last 30 lines) ---"
                echo "$_fw_dump" | tail -n 30 >&2
            fi
            return 1
        fi
        sleep 1
        elapsed=$((elapsed + 1))
    done
    log_error "Timeout (${timeout}s) waiting for: $pattern"
    local _dump
    if [ -n "${FLASH_AGENT_PORT:-}" ]; then
        _dump=$(curl -sS "http://host.docker.internal:${FLASH_AGENT_PORT}/log" 2>/dev/null || true)
    else
        _dump=$(cat "$SERIAL_LOG" 2>/dev/null || true)
    fi
    if [ -n "$_dump" ]; then
        log_error "--- serial.log (last 30 lines) ---"
        echo "$_dump" | tail -n 30 >&2
    fi
    return 1
}

# wait_firmware_ready [timeout_sec]
# Waits for pipeline to start and the first MQTT connection.
# Returns 1 if the firmware fails to reach the "pipeline ready" sentinel so
# that the caller (systest_setup) can apply retry logic.
wait_firmware_ready() {
    log_debug "wait_firmware_ready: mode=$RUN_MODE"
    local timeout="${1:-90}"

    # The MQTT-connection and ingress-subscription waits are also proportional
    # to the boot timeout.
    local mqtt_timeout=$(( timeout / 2 ))
    [ "$mqtt_timeout" -lt 30 ] && mqtt_timeout=30

    log_info "Waiting for [SYSTEST] pipeline ready (timeout ${timeout}s)..."
    if ! wait_serial "\[SYSTEST\] pipeline ready" "$timeout"; then
        return 1
    fi
    log_info "Waiting for MQTT broker connection..."
    if ! wait_serial "Connected to broker" "$mqtt_timeout"; then
        log_warn "MQTT connection not seen in serial log — tests may fail"
    fi

    # Wait for the firmware-side ingress subscription sentinel.
    # Non-fatal: tests that use tcp_listen / http_pull ingress don't log this.
    # We poll directly to avoid printing a noisy timeout error when it's absent.
    local sub_elapsed=0
    local sub_timeout=$(( mqtt_timeout / 2 ))
    [ "$sub_timeout" -lt 10 ] && sub_timeout=10
    while [ "$sub_elapsed" -lt "$sub_timeout" ]; do
        local _sub_log
        if [ -n "${FLASH_AGENT_PORT:-}" ]; then
            _sub_log=$(curl -sS "http://host.docker.internal:${FLASH_AGENT_PORT}/log" 2>/dev/null || true)
        else
            _sub_log=$(cat "$SERIAL_LOG" 2>/dev/null || true)
        fi
        if echo "$_sub_log" | grep -q "\[SYSTEST\] ingress subscribed"; then
            log_info "Ingress MQTT subscription confirmed"
            break
        fi
        sleep 1
        sub_elapsed=$(( sub_elapsed + 1 ))
    done

    # Wait for the egress mqtt_pub to connect to the broker.
    # The egress connection can lag several seconds behind the ingress —
    # sending test messages before the egress is ready causes them to be dropped.
    local egr_elapsed=0
    local egr_timeout="$sub_timeout"
    while [ "$egr_elapsed" -lt "$egr_timeout" ]; do
        local _egr_log
        if [ -n "${FLASH_AGENT_PORT:-}" ]; then
            _egr_log=$(curl -sS "http://host.docker.internal:${FLASH_AGENT_PORT}/log" 2>/dev/null || true)
        else
            _egr_log=$(cat "$SERIAL_LOG" 2>/dev/null || true)
        fi
        if echo "$_egr_log" | grep -q "mqtt_pub: Connected to broker"; then
            log_info "Egress MQTT connection confirmed"
            break
        fi
        sleep 1
        egr_elapsed=$(( egr_elapsed + 1 ))
    done

    sleep 1
    log_info "Firmware ready"
}

# ---------------------------------------------------------------------------
# MQTT helpers
# ---------------------------------------------------------------------------

mqtt_publish() {
    local topic="$1"
    local payload="$2"
    log_debug "mqtt_publish: host=$MQTT_HOST port=$MQTT_PORT topic=$topic payload=$payload"
    if ! mosquitto_pub -h "$MQTT_HOST" -p "$MQTT_PORT" -t "$topic" -m "$payload"; then
        log_error "mqtt_publish FAILED: mosquitto_pub returned $?"
        return 1
    fi
    log_debug "mqtt_publish: OK"
}

# mqtt_subscribe_bg <topic> [timeout_sec]
# Subscribes in background, writes exactly one message to a temp file.
# Prints the path to the temp file.
#
# NOTE: This function is intentionally called via command substitution
#   recv_file=$(mqtt_subscribe_bg ...)
# which runs it in a subshell, so MQTT_SUB_PID set here is NOT visible in the
# parent shell. The PID is therefore also appended to a per-test PID file so
# that systest_teardown can reap it and mqtt_wait_result can poll the file
# rather than relying on `wait`.
mqtt_subscribe_bg() {
    local topic="$1"
    local timeout="${2:-${MQTT_RESULT_TIMEOUT:-30}}"
    local out_file
    out_file="${SYSTEST_TMP}/mqtt_recv_$(date +%s%N 2>/dev/null || date +%s).txt"
    : > "$out_file"
    log_debug "mqtt_subscribe_bg: host=$MQTT_HOST port=$MQTT_PORT topic=$topic timeout=${timeout}s out=$out_file"
    mosquitto_sub -h "$MQTT_HOST" -p "$MQTT_PORT" -t "$topic" \
                  -C 1 -W "$timeout" > "$out_file" 2>/dev/null &
    MQTT_SUB_PID=$!
    log_debug "mqtt_subscribe_bg: started mosquitto_sub pid=$MQTT_SUB_PID"
    # Persist PID so the parent shell can clean up (MQTT_SUB_PID does not
    # cross the command-substitution subshell boundary).
    echo "$MQTT_SUB_PID" >> "${SYSTEST_TMP}/mqtt_sub_pids.txt"
    # Wait for the subscriber to connect and register its subscription with the
    # broker before returning. Without this the caller may publish before the
    # subscription is established and the egress message is lost (no QoS/retain).
    # 3 s gives enough margin even when the host is under load (e.g. gaming).
    sleep 3
    if ! kill -0 "$MQTT_SUB_PID" 2>/dev/null; then
        log_debug "mqtt_subscribe_bg: WARNING — mosquitto_sub pid=$MQTT_SUB_PID exited early"
    else
        log_debug "mqtt_subscribe_bg: mosquitto_sub pid=$MQTT_SUB_PID still running, subscription likely active"
    fi
    echo "$out_file"
}

# mqtt_wait_result <recv_file> [timeout_sec]
# Polls the output file written by a background mosquitto_sub until a message
# arrives or the timeout expires.  Returns 0 and prints the payload on success.
#
# We poll the file rather than using `wait $MQTT_SUB_PID` because
# mqtt_subscribe_bg is called via command substitution, meaning MQTT_SUB_PID
# is set in a subshell and is NOT visible here.
mqtt_wait_result() {
    local recv_file="$1"
    local timeout="${2:-${MQTT_RESULT_TIMEOUT:-30}}"
    local elapsed=0
    log_debug "mqtt_wait_result: file=$recv_file timeout=${timeout}s"
    while [ "$elapsed" -lt "$timeout" ]; do
        if [ -s "$recv_file" ]; then
            local payload
            payload=$(cat "$recv_file")
            log_debug "mqtt_wait_result: received after ${elapsed}s — $(echo "$payload" | head -c 200)"
            echo "$payload"
            return 0
        fi
        sleep 1
        elapsed=$((elapsed + 1))
    done
    log_debug "mqtt_wait_result: TIMEOUT after ${timeout}s — no data in $recv_file"
    return 1
}

# ---------------------------------------------------------------------------
# DLQ assertion
# ---------------------------------------------------------------------------

# assert_dlq_count <expected> [timeout_sec]
# Polls the [SYSTEST] dlq:<n> sentinel in $SERIAL_LOG until the expected count
# is seen (or timeout). The monitoring task in system_test_main.c logs this
# line every second.
assert_dlq_count() {
    local expected="$1"
    local timeout="${2:-${MQTT_RESULT_TIMEOUT:-15}}"
    local count="-1"
    local elapsed=0
    log_info "Waiting for DLQ count = $expected..."
    while [ "$elapsed" -lt "$timeout" ]; do
        # Find the last [SYSTEST] dlq:<n> line and extract the number
        local last_line log_content
        if [ -n "${FLASH_AGENT_PORT:-}" ]; then
            log_content=$(curl -sS \
                "http://host.docker.internal:${FLASH_AGENT_PORT}/log" 2>/dev/null || true)
        else
            log_content=$(cat "$SERIAL_LOG" 2>/dev/null || true)
        fi
        last_line=$(echo "$log_content" | grep -aoE '\[SYSTEST\] dlq:[0-9]+' | tail -1 || true)
        if [ -n "$last_line" ]; then
            count="${last_line##*:}"
            if [ "$count" -eq "$expected" ]; then
                log_info "DLQ count = $count (expected $expected)"
                return 0
            fi
        fi
        sleep 1
        elapsed=$((elapsed + 1))
    done
    log_error "DLQ count timeout: expected $expected, last seen $count"
    return 1
}

# ---------------------------------------------------------------------------
# Device TCP port reachability
# ---------------------------------------------------------------------------

# wait_for_device_port <ip> <port> [timeout_sec]
# Polls with nc until a TCP connection to ip:port succeeds or timeout expires.
# Use this before connecting to device-side servers (mqtt_listen, tcp_listen)
# to ensure the device has finished setting up its listener sockets.
# Returns 0 on success, 1 on timeout.
wait_for_device_port() {
    local ip="$1"
    local port="$2"
    local timeout="${3:-90}"
    local elapsed=0
    log_info "Waiting for device port ${ip}:${port} (timeout ${timeout}s)..."
    while [ "$elapsed" -lt "$timeout" ]; do
        if nc -z -w 5 "$ip" "$port" 2>/dev/null; then
            log_info "Device port ${ip}:${port} is reachable"
            # The nc -z probe opens a real TCP connection that the device's
            # sequential accept loop will pick up.  Give the device time to
            # drain that probe connection before the real client connects.
            sleep 2
            return 0
        fi
        sleep 2
        elapsed=$((elapsed + 2))
    done
    log_error "Device port ${ip}:${port} not reachable after ${timeout}s"
    return 1
}

# ---------------------------------------------------------------------------
# Convenience: standard MQTT test setup
# ---------------------------------------------------------------------------

# systest_setup <config_filename>
# Starts broker, generates NVS image from the named config, starts firmware,
# and waits for ready.
systest_setup() {
    local config_name="$1"
    local config_path="${SYSTEST_CONFIGS}/${config_name}"
    log_debug "systest_setup: config=$config_name mode=$RUN_MODE MQTT=${MQTT_HOST}:${MQTT_PORT} HOST_IP=$HOST_IP"
    # Source IDF early so that PATH includes required tools.
    # gen_nvs_image also calls ensure_idf, but it runs in a $() subshell
    # whose PATH changes are lost when the subshell exits.
    ensure_idf
    if [ ! -f "$config_path" ]; then
        log_error "Config not found: $config_path"
        exit 1
    fi
    start_mqtt_broker
    local nvs_bin
    nvs_bin=$(gen_nvs_image "$config_path")
    log_debug "systest_setup: NVS image=$nvs_bin"

    start_firmware "$nvs_bin"
    if ! wait_firmware_ready; then
        exit 1
    fi
}

# systest_teardown
# Stops all background services started by systest_setup.
systest_teardown() {
    # Disable errexit so that a failure in one stop function does not abort
    # the rest of the cleanup (this runs inside an EXIT trap).
    set +e
    log_debug "systest_teardown: stopping all services..."
    stop_firmware
    stop_mqtt_broker
    stop_http_server
    stop_tcp_listener
    stop_http_post_receiver
    stop_http_auth_server
    stop_aws_mock
    stop_azure_mock
    stop_gcp_mock
    # Stop WireGuard Docker server if wireguard_helpers.sh was sourced.
    if type stop_wg_server &>/dev/null; then
        stop_wg_server
    fi
    # Stop InfluxDB/Grafana Docker containers if influxdb_helpers.sh was sourced.
    if type stop_influxdb &>/dev/null; then
        stop_influxdb
    fi
    if type stop_grafana &>/dev/null; then
        stop_grafana
    fi
    # Reap any lingering background mosquitto_sub processes.  Their PIDs were
    # written to the PID file by mqtt_subscribe_bg (MQTT_SUB_PID itself does
    # not survive the command-substitution subshell boundary).
    if [ -f "${SYSTEST_TMP}/mqtt_sub_pids.txt" ]; then
        while IFS= read -r pid; do
            kill "$pid" 2>/dev/null || true
        done < "${SYSTEST_TMP}/mqtt_sub_pids.txt"
        rm -f "${SYSTEST_TMP}/mqtt_sub_pids.txt"
    fi
}

# ---------------------------------------------------------------------------
# Pass / fail reporting
# ---------------------------------------------------------------------------

systest_pass() {
    local test_id="$1"
    printf "${_GRN}PASS${_RST} %s\n" "$test_id"
    exit 0
}

# systest_fail <test_id> <reason>
systest_fail() {
    local test_id="$1"
    local reason="${2:-}"
    printf "${_RED}FAIL${_RST} %s" "$test_id"
    [ -n "$reason" ] && printf " — %s" "$reason"
    printf "\n"
    # Show diagnostic lines (ingress recv, filter rejected, dlq) when present
    local _fail_log
    if [ -n "${FLASH_AGENT_PORT:-}" ]; then
        _fail_log=$(curl -sS "http://host.docker.internal:${FLASH_AGENT_PORT}/log" 2>/dev/null || true)
    else
        _fail_log=$(cat "$SERIAL_LOG" 2>/dev/null || true)
    fi
    if echo "$_fail_log" | grep -qE '\[SYSTEST\] ingress recv|Filter.*rejected|\[SYSTEST\] dlq:'; then
        log_info "Serial log (ingress recv / filter rejected / dlq):"
        echo "$_fail_log" | grep -E '\[SYSTEST\] ingress recv|Filter.*rejected|\[SYSTEST\] dlq:' || true
    fi
    log_info "Last 50 lines of serial log:"
    echo "$_fail_log" | tail -n 100 || true
    exit 1
}
