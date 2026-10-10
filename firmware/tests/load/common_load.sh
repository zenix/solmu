#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# common_load.sh — load test helpers, extends system/common.sh
#
# Source this file at the top of every load test script:
#   . "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"
#
# Provides:
#   loadtest_setup <config.json> <test_id>
#   loadtest_teardown
#   run_warmup <pub_topic> [rate] [duration]
#   run_load_phase <pub_topic> <sub_topic> <rate> <duration> <prefix>
#   compute_metrics <prefix>
#   loadtest_pass <test_id>
#   loadtest_fail <test_id> <reason>

set -euo pipefail

LOAD_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SYSTEST_DIR="$(cd "${LOAD_DIR}/../system" && pwd)"

# Source system common — provides systest_setup, systest_teardown, wait_serial,
# flash_nvs_partition, start_device_monitor, start_mqtt_broker, etc.
. "${SYSTEST_DIR}/common.sh"

# Override config path to point at load test configs
SYSTEST_CONFIGS="${LOAD_DIR}/configs"

LOAD_TOOLS="${LOAD_DIR}/tools"
LOAD_RESULTS="${REPO_ROOT}/.load_results"
mkdir -p "$LOAD_RESULTS"

# ---------------------------------------------------------------------------
# Tunables (override via environment)
# ---------------------------------------------------------------------------

LOAD_WARMUP_S="${LOAD_WARMUP_S:-5}"
LOAD_DURATION_S="${LOAD_DURATION_S:-60}"
LOAD_RATE_MSG_S="${LOAD_RATE_MSG_S:-10}"
LOAD_DRAIN_S="${LOAD_DRAIN_S:-5}"

# Ramp defaults
LOAD_RAMP_START="${LOAD_RAMP_START:-1}"
LOAD_RAMP_STEP="${LOAD_RAMP_STEP:-5}"
LOAD_RAMP_STEP_S="${LOAD_RAMP_STEP_S:-10}"
LOAD_RAMP_MAX="${LOAD_RAMP_MAX:-100}"

# Inter-test cooldown
LOAD_COOLDOWN_S="${LOAD_COOLDOWN_S:-10}"

# Result directory for current test (set by loadtest_setup)
LOAD_RESULT_DIR=""
METRICS_COLLECTOR_PID=""

# ---------------------------------------------------------------------------
# MQTT auth/TLS args (populated by _build_mqtt_auth_args)
# Set LOAD_MQTT_USER, LOAD_MQTT_PASS, LOAD_MQTT_CAFILE, LOAD_MQTT_CERTFILE,
# LOAD_MQTT_KEYFILE environment variables to enable auth/TLS for sender/receiver.
# ---------------------------------------------------------------------------
LOAD_MQTT_AUTH_ARGS=()

_build_mqtt_auth_args() {
    LOAD_MQTT_AUTH_ARGS=()
    if [ -n "${LOAD_MQTT_USER:-}" ]; then
        LOAD_MQTT_AUTH_ARGS+=(--username "$LOAD_MQTT_USER")
        LOAD_MQTT_AUTH_ARGS+=(--password "${LOAD_MQTT_PASS:-}")
    fi
    if [ -n "${LOAD_MQTT_CAFILE:-}" ]; then
        LOAD_MQTT_AUTH_ARGS+=(--cafile "$LOAD_MQTT_CAFILE")
    fi
    if [ -n "${LOAD_MQTT_CERTFILE:-}" ]; then
        LOAD_MQTT_AUTH_ARGS+=(--certfile "$LOAD_MQTT_CERTFILE")
    fi
    if [ -n "${LOAD_MQTT_KEYFILE:-}" ]; then
        LOAD_MQTT_AUTH_ARGS+=(--keyfile "$LOAD_MQTT_KEYFILE")
    fi
}

# ---------------------------------------------------------------------------
# Prerequisite check — runs at source time, before NVS flash or firmware boot
# ---------------------------------------------------------------------------
_check_python_dep() {
    if ! python3 -c "import $1" 2>/dev/null; then
        echo "FATAL: Python module '$1' not found. Install with:" >&2
        echo "  pip install $2   # into the active venv/environment" >&2
        exit 1
    fi
}
_check_python_dep paho.mqtt.client paho-mqtt
_check_python_dep requests requests

# ---------------------------------------------------------------------------
# loadtest_setup <config_name> <test_id>
# ---------------------------------------------------------------------------
loadtest_setup() {
    local config_name="$1"
    local test_id="$2"
    local ts
    ts=$(date +%Y%m%d_%H%M%S)
    LOAD_RESULT_DIR="${LOAD_RESULTS}/${test_id}_${ts}"
    mkdir -p "$LOAD_RESULT_DIR"

    log_info "Load test ${test_id}: results → ${LOAD_RESULT_DIR}"

    # Build auth/TLS args for sender/receiver tools
    _build_mqtt_auth_args

    if [ "${LOAD_CUSTOM_BROKER:-}" = "1" ]; then
        # Caller started the broker (e.g. auth or TLS) — flash NVS + boot firmware
        local config_path="${SYSTEST_CONFIGS}/${config_name}"
        ensure_idf
        if [ ! -f "$config_path" ]; then
            log_error "Config not found: $config_path"
            exit 1
        fi
        local nvs_bin
        nvs_bin=$(gen_nvs_image "$config_path")
        start_firmware "$nvs_bin"
        if ! wait_firmware_ready; then exit 1; fi
    elif [ "${LOAD_NO_MQTT_WAIT:-}" = "1" ]; then
        # TCP-only pipeline: flash and boot without waiting for MQTT broker.
        local config_path="${SYSTEST_CONFIGS}/${config_name}"
        ensure_idf
        if [ ! -f "$config_path" ]; then
            log_error "Config not found: $config_path"
            exit 1
        fi
        start_mqtt_broker
        local nvs_bin
        nvs_bin=$(gen_nvs_image "$config_path")
        start_firmware "$nvs_bin"
    else
        # Delegate to systest_setup for NVS flash + firmware boot + wait_firmware_ready
        systest_setup "$config_name"
    fi

    # Start background metrics collector
    python3 "${LOAD_TOOLS}/metrics_collector.py" \
        --serial-log "$SERIAL_LOG" \
        --output "${LOAD_RESULT_DIR}/metrics.jsonl" \
        --interval 0.5 \
        > "${LOAD_RESULT_DIR}/metrics_collector.log" 2>&1 &
    METRICS_COLLECTOR_PID=$!
    echo "$METRICS_COLLECTOR_PID" > "${LOAD_RESULT_DIR}/metrics_collector.pid"
    log_info "Metrics collector started (pid $METRICS_COLLECTOR_PID)"
}

# ---------------------------------------------------------------------------
# loadtest_teardown
# ---------------------------------------------------------------------------
loadtest_teardown() {
    set +e
    # Stop metrics collector
    if [ -n "${METRICS_COLLECTOR_PID:-}" ] && kill -0 "$METRICS_COLLECTOR_PID" 2>/dev/null; then
        kill "$METRICS_COLLECTOR_PID" 2>/dev/null || true
        wait "$METRICS_COLLECTOR_PID" 2>/dev/null || true
    fi
    # Stop any load receiver
    if [ -n "${LOAD_RECV_PID:-}" ] && kill -0 "$LOAD_RECV_PID" 2>/dev/null; then
        kill "$LOAD_RECV_PID" 2>/dev/null || true
        wait "$LOAD_RECV_PID" 2>/dev/null || true
    fi
    # Delegate to systest_teardown for firmware/broker/etc cleanup
    systest_teardown
    set -e
}

# ---------------------------------------------------------------------------
# run_warmup <pub_topic> [rate] [duration]
# ---------------------------------------------------------------------------
run_warmup() {
    local topic="$1"
    local rate="${2:-2}"
    local duration="${3:-$LOAD_WARMUP_S}"

    log_info "Warmup: ${rate} msg/s for ${duration}s on ${topic}"
    python3 "${LOAD_TOOLS}/mqtt_sender.py" \
        --host "$MQTT_HOST" --port "$MQTT_PORT" \
        --topic "$topic" \
        --rate "$rate" --duration "$duration" \
        --qos 0 --label "warmup" \
        "${LOAD_MQTT_AUTH_ARGS[@]+"${LOAD_MQTT_AUTH_ARGS[@]}"}" \
        > "${LOAD_RESULT_DIR}/warmup_sender.log" 2>&1
    # Brief pause to let device process remaining warmup messages
    sleep 2
}

# ---------------------------------------------------------------------------
# filter_warmup_bleed <sent_file> <recv_file>
# Removes received records whose ts_sent is before the first ts_sent in the
# sent file (i.e. warmup messages that bled into the sustained receiver).
# ---------------------------------------------------------------------------
filter_warmup_bleed() {
    local sent_file="$1"
    local recv_file="$2"
    [ -f "$sent_file" ] && [ -f "$recv_file" ] || return 0
    python3 -c "
import json
with open('${sent_file}') as f:
    first = json.loads(f.readline())
    min_ts = first.get('ts_sent', 0)
with open('${recv_file}') as f:
    lines = f.readlines()
with open('${recv_file}', 'w') as f:
    for line in lines:
        r = json.loads(line)
        if r.get('ts_sent', 0) >= min_ts:
            f.write(line)
" 2>/dev/null || true
}

# ---------------------------------------------------------------------------
# run_load_phase <pub_topic> <sub_topic> <rate> <duration> <prefix>
# ---------------------------------------------------------------------------
run_load_phase() {
    local pub_topic="$1"
    local sub_topic="$2"
    local rate="$3"
    local duration="$4"
    local prefix="$5"
    local sent_file="${LOAD_RESULT_DIR}/${prefix}_sent.jsonl"
    local recv_file="${LOAD_RESULT_DIR}/${prefix}_recv.jsonl"
    local recv_duration=$(( duration + LOAD_DRAIN_S + 15 ))

    log_info "Load phase '${prefix}': ${rate} msg/s for ${duration}s"

    # Start MQTT receiver in background
    python3 "${LOAD_TOOLS}/mqtt_receiver.py" \
        --host "$MQTT_HOST" --port "$MQTT_PORT" \
        --topic "$sub_topic" \
        --output "$recv_file" \
        --duration "$recv_duration" \
        "${LOAD_MQTT_AUTH_ARGS[@]+"${LOAD_MQTT_AUTH_ARGS[@]}"}" \
        > "${LOAD_RESULT_DIR}/${prefix}_receiver.log" 2>&1 &
    LOAD_RECV_PID=$!
    sleep 1  # let receiver subscribe

    # Verify receiver is still alive (catches missing dependencies, connection errors)
    if ! kill -0 "$LOAD_RECV_PID" 2>/dev/null; then
        log_error "MQTT receiver died on startup — see ${LOAD_RESULT_DIR}/${prefix}_receiver.log"
        cat "${LOAD_RESULT_DIR}/${prefix}_receiver.log" >&2 2>/dev/null || true
        return 1
    fi

    # Run sender (blocking)
    python3 "${LOAD_TOOLS}/mqtt_sender.py" \
        --host "$MQTT_HOST" --port "$MQTT_PORT" \
        --topic "$pub_topic" \
        --rate "$rate" --duration "$duration" \
        --output "$sent_file" \
        --qos 0 --label "$prefix" \
        "${LOAD_MQTT_AUTH_ARGS[@]+"${LOAD_MQTT_AUTH_ARGS[@]}"}" \
        > "${LOAD_RESULT_DIR}/${prefix}_sender.log" 2>&1

    # Wait for in-flight messages to drain through the device
    log_info "Draining (${LOAD_DRAIN_S}s)..."
    sleep "$LOAD_DRAIN_S"

    # Stop receiver
    kill "$LOAD_RECV_PID" 2>/dev/null || true
    wait "$LOAD_RECV_PID" 2>/dev/null || true
    LOAD_RECV_PID=""

    # Filter out warmup bleed (messages received before the first sent timestamp)
    filter_warmup_bleed "$sent_file" "$recv_file"
}

# ---------------------------------------------------------------------------
# run_ramp_phase <pub_topic> <sub_topic> <prefix>
# Uses LOAD_RAMP_* variables for ramp parameters.
# ---------------------------------------------------------------------------
run_ramp_phase() {
    local pub_topic="$1"
    local sub_topic="$2"
    local prefix="$3"
    local sent_file="${LOAD_RESULT_DIR}/${prefix}_sent.jsonl"
    local recv_file="${LOAD_RESULT_DIR}/${prefix}_recv.jsonl"

    # Calculate total ramp duration
    local n_steps=$(( (LOAD_RAMP_MAX - LOAD_RAMP_START) / LOAD_RAMP_STEP + 1 ))
    local total_ramp_s=$(( n_steps * LOAD_RAMP_STEP_S ))
    local recv_duration=$(( total_ramp_s + 30 ))

    log_info "Ramp phase: ${LOAD_RAMP_START}→${LOAD_RAMP_MAX} msg/s (+${LOAD_RAMP_STEP} every ${LOAD_RAMP_STEP_S}s)"

    # Start receiver
    python3 "${LOAD_TOOLS}/mqtt_receiver.py" \
        --host "$MQTT_HOST" --port "$MQTT_PORT" \
        --topic "$sub_topic" \
        --output "$recv_file" \
        --duration "$recv_duration" \
        "${LOAD_MQTT_AUTH_ARGS[@]+"${LOAD_MQTT_AUTH_ARGS[@]}"}" \
        > "${LOAD_RESULT_DIR}/${prefix}_receiver.log" 2>&1 &
    LOAD_RECV_PID=$!
    sleep 1

    # Verify receiver is still alive
    if ! kill -0 "$LOAD_RECV_PID" 2>/dev/null; then
        log_error "MQTT receiver died on startup — see ${LOAD_RESULT_DIR}/${prefix}_receiver.log"
        cat "${LOAD_RESULT_DIR}/${prefix}_receiver.log" >&2 2>/dev/null || true
        return 1
    fi

    # Run ramp sender (blocking)
    python3 "${LOAD_TOOLS}/mqtt_sender.py" \
        --host "$MQTT_HOST" --port "$MQTT_PORT" \
        --topic "$pub_topic" \
        --ramp-start "$LOAD_RAMP_START" \
        --ramp-step "$LOAD_RAMP_STEP" \
        --ramp-step-duration "$LOAD_RAMP_STEP_S" \
        --ramp-max "$LOAD_RAMP_MAX" \
        --output "$sent_file" \
        --qos 0 --label "$prefix" \
        "${LOAD_MQTT_AUTH_ARGS[@]+"${LOAD_MQTT_AUTH_ARGS[@]}"}" \
        > "${LOAD_RESULT_DIR}/${prefix}_sender.log" 2>&1

    log_info "Ramp done, draining (10s)..."
    sleep 10

    kill "$LOAD_RECV_PID" 2>/dev/null || true
    wait "$LOAD_RECV_PID" 2>/dev/null || true
    LOAD_RECV_PID=""
}

# ---------------------------------------------------------------------------
# compute_metrics <prefix> [extra_flags...]
# ---------------------------------------------------------------------------
compute_metrics() {
    local prefix="$1"
    shift
    local extra_flags=("$@")

    python3 "${LOAD_TOOLS}/report_generator.py" \
        --sent "${LOAD_RESULT_DIR}/${prefix}_sent.jsonl" \
        --recv "${LOAD_RESULT_DIR}/${prefix}_recv.jsonl" \
        --metrics "${LOAD_RESULT_DIR}/metrics.jsonl" \
        --output "${LOAD_RESULT_DIR}/${prefix}_report.json" \
        --text-output "${LOAD_RESULT_DIR}/${prefix}_report.txt" \
        "${extra_flags[@]+"${extra_flags[@]}"}"

    # Generate per-test HTML report
    python3 "${LOAD_TOOLS}/html_report_generator.py" \
        --results-dir "$LOAD_RESULT_DIR" \
        --output "${LOAD_RESULT_DIR}/report.html" \
        2>/dev/null || true
}

# ---------------------------------------------------------------------------
# validate_load_results <prefix> [max_loss_pct]
#   Reads the JSON report and validates basic sanity.
#   Returns 0 on success, 1 on failure (prints reason to stderr).
# ---------------------------------------------------------------------------
validate_load_results() {
    local prefix="$1"
    local max_loss="${2:-5}"
    local report_json="${LOAD_RESULT_DIR}/${prefix}_report.json"

    if [ ! -f "$report_json" ]; then
        log_error "Report not found: $report_json"
        return 1
    fi

    local recv lost_pct
    recv=$(python3 -c "import json; r=json.load(open('$report_json')); print(r['messages']['received'])")
    loss_pct=$(python3 -c "import json; r=json.load(open('$report_json')); print(r['messages']['loss_pct'])")

    if [ "$recv" -eq 0 ]; then
        log_error "Validation: 0 messages received (check receiver logs)"
        return 1
    fi

    if python3 -c "import sys; sys.exit(0 if $loss_pct <= $max_loss else 1)"; then
        return 0
    else
        log_error "Validation: loss ${loss_pct}% exceeds max ${max_loss}%"
        return 1
    fi
}

# ---------------------------------------------------------------------------
# loadtest_pass / loadtest_fail
# ---------------------------------------------------------------------------
loadtest_pass() {
    local test_id="$1"
    printf "${_GRN}PASS${_RST} %s (results: %s)\n" "$test_id" "$LOAD_RESULT_DIR"
    echo "PASS $test_id $LOAD_RESULT_DIR" >> "${LOAD_RESULTS}/summary.log"
    exit 0
}

loadtest_fail() {
    local test_id="$1"
    local reason="$2"
    printf "${_RED}FAIL${_RST} %s — %s\n" "$test_id" "$reason"
    echo "FAIL $test_id $reason" >> "${LOAD_RESULTS}/summary.log"
    exit 1
}
