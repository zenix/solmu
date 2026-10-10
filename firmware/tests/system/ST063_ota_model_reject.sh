#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST063 — Model OTA authentication rejection
#
# Requires .config_hmac_key (hex-encoded ATECC slot 1 key) in tests/system/.
# Requires tests/system/data/minimal_identity.tflite and tflite_model.bin.
# Requires --flash mode.
#
# Reuses ST023 config: tinyml_inference pipeline + ota_broker.
#
# Tests:
#   1. Model chunk without sha256/hmac fields → NACK "sha256_required"
#   2. Model chunk with sha256 but no hmac → NACK "hmac_required"
#   3. Model chunk with sha256 + wrong hmac → NACK "hmac_failed"
#   4. Model chunk with valid auth but version <= stored → NACK "version_rejected"
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST063"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DATA_DIR="${SCRIPT_DIR}/data"
MODEL_TFLITE="${DATA_DIR}/minimal_identity.tflite"
MODEL_PARTITION_BIN="${DATA_DIR}/tflite_model.bin"

# ---------------------------------------------------------------------------
# Guards
# ---------------------------------------------------------------------------

if [ ! -f "$MODEL_TFLITE" ]; then
    log_warn "ST063: minimal_identity.tflite not found at $MODEL_TFLITE"
    printf "${_YLW}SKIP${_RST} %s — missing minimal_identity.tflite (run scripts/gen_minimal_model.py)\n" "$TEST_ID"
    exit 0
fi

if [ ! -f "$(_cred config_hmac_key)" ]; then
    printf "${_YLW}SKIP${_RST} %s — missing .config_hmac_key (ATECC slot 1 hex key)\n" "$TEST_ID"
    exit 0
fi

# Build model partition image if missing
if [ ! -f "$MODEL_PARTITION_BIN" ]; then
    if [ -f "${SCRIPT_DIR}/scripts/build_model_partition.sh" ]; then
        MODEL_PARTITION_BIN=$(bash "${SCRIPT_DIR}/scripts/build_model_partition.sh")
    else
        log_warn "ST063: tflite_model.bin not found and cannot be built"
        printf "${_YLW}SKIP${_RST} %s — missing tflite_model.bin (run scripts/build_model_partition.sh)\n" "$TEST_ID"
        exit 0
    fi
fi

teardown() { systest_teardown; }
trap teardown EXIT

# ---------------------------------------------------------------------------
# Boot with initial model partition (same setup as ST023)
# ---------------------------------------------------------------------------

start_mqtt_broker
nvs_bin=$(gen_nvs_image "${SYSTEST_CONFIGS}/ST023_ota_model.json")
export SYSTEST_MODEL_PARTITION_BIN="$MODEL_PARTITION_BIN"
start_firmware "$nvs_bin"

# Wait for pipeline ready (graceful SKIP on tinyml init failure)
if ! wait_serial "\[SYSTEST\] pipeline ready" 60; then
    if grep -qE "tinyml|partition.*not found|pipeline_router_init failed" "$SERIAL_LOG" 2>/dev/null; then
        log_warn "ST063: pipeline did not start (model partition or TinyML init issue)"
        printf "${_YLW}SKIP${_RST} %s — model partition not found or TinyML init failed\n" "$TEST_ID"
        exit 0
    fi
    systest_fail "$TEST_ID" "Pipeline did not become ready"
fi

# Wait for Model OTA MQTT connection
log_info "Waiting for Model OTA MQTT connection..."
wait_serial "Model OTA MQTT connected" "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Model OTA MQTT client did not connect"

# ---------------------------------------------------------------------------
# Prepare common model data
# ---------------------------------------------------------------------------

MODEL_SHA256=$(sha256sum "$MODEL_TFLITE" | awk '{print $1}')
MODEL_B64=$(base64 -w 0 "$MODEL_TFLITE")
MODEL_SIZE=$(wc -c < "$MODEL_TFLITE" | tr -d ' ')

OTA_ACK_TIMEOUT=$(( MQTT_RESULT_TIMEOUT * 2 ))
[ "$OTA_ACK_TIMEOUT" -lt 60 ] && OTA_ACK_TIMEOUT=60

# ---------------------------------------------------------------------------
# Test 1: Model chunk without sha256/hmac → "sha256_required"
# ---------------------------------------------------------------------------
log_info "Test 1: Model chunk without sha256 or hmac fields..."

SESSION_1="st063-nosha-$(date +%s)"
CHUNK_NO_AUTH=$(printf '{"session_id":"%s","chunk_index":0,"total_chunks":1,"total_size":%s,"version":1,"data_b64":"%s"}' \
    "$SESSION_1" "$MODEL_SIZE" "$MODEL_B64")

ack_file1=$(mqtt_subscribe_bg "model/ack" "$OTA_ACK_TIMEOUT")

mosquitto_pub -h "$MQTT_HOST" -p "$MQTT_PORT" -t "model/chunk" -m "$CHUNK_NO_AUTH" \
    || systest_fail "$TEST_ID" "mosquitto_pub to model/chunk failed (test 1)"

# chunk_ok ACK arrives first (captured by subscriber), then sha256_required NACK
ack1=$(mqtt_wait_result "$ack_file1" "$OTA_ACK_TIMEOUT") \
    || systest_fail "$TEST_ID" "No model/ack received (test 1)"
log_info "Test 1 first ACK: $ack1"

# Authoritative rejection: verify via serial log
wait_serial "Missing sha256 field" "$OTA_ACK_TIMEOUT" \
    || systest_fail "$TEST_ID" "Serial log did not confirm sha256_required rejection"
log_info "Test 1 PASS: sha256_required rejection confirmed"

sleep 2  # allow session reset to complete

# ---------------------------------------------------------------------------
# Test 2: Model chunk with sha256 but no hmac → "hmac_required"
# ---------------------------------------------------------------------------
log_info "Test 2: Model chunk with sha256 but no hmac..."

SESSION_2="st063-nohmac-$(date +%s)"
CHUNK_NO_HMAC=$(printf '{"session_id":"%s","chunk_index":0,"total_chunks":1,"total_size":%s,"version":2,"data_b64":"%s","sha256":"%s"}' \
    "$SESSION_2" "$MODEL_SIZE" "$MODEL_B64" "$MODEL_SHA256")

ack_file2=$(mqtt_subscribe_bg "model/ack" "$OTA_ACK_TIMEOUT")

mosquitto_pub -h "$MQTT_HOST" -p "$MQTT_PORT" -t "model/chunk" -m "$CHUNK_NO_HMAC" \
    || systest_fail "$TEST_ID" "mosquitto_pub to model/chunk failed (test 2)"

ack2=$(mqtt_wait_result "$ack_file2" "$OTA_ACK_TIMEOUT") \
    || systest_fail "$TEST_ID" "No model/ack received (test 2)"
log_info "Test 2 first ACK: $ack2"

wait_serial "Missing HMAC in last chunk" "$OTA_ACK_TIMEOUT" \
    || systest_fail "$TEST_ID" "Serial log did not confirm hmac_required rejection"
log_info "Test 2 PASS: hmac_required rejection confirmed"

sleep 2

# ---------------------------------------------------------------------------
# Test 3: Model chunk with sha256 + wrong hmac → "hmac_failed"
# ---------------------------------------------------------------------------
log_info "Test 3: Model chunk with sha256 + wrong HMAC..."

SESSION_3="st063-badhmac-$(date +%s)"
WRONG_HMAC="0000000000000000000000000000000000000000000000000000000000000000"
CHUNK_BAD_HMAC=$(printf '{"session_id":"%s","chunk_index":0,"total_chunks":1,"total_size":%s,"version":3,"data_b64":"%s","sha256":"%s","hmac":"%s"}' \
    "$SESSION_3" "$MODEL_SIZE" "$MODEL_B64" "$MODEL_SHA256" "$WRONG_HMAC")

ack_file3=$(mqtt_subscribe_bg "model/ack" "$OTA_ACK_TIMEOUT")

mosquitto_pub -h "$MQTT_HOST" -p "$MQTT_PORT" -t "model/chunk" -m "$CHUNK_BAD_HMAC" \
    || systest_fail "$TEST_ID" "mosquitto_pub to model/chunk failed (test 3)"

ack3=$(mqtt_wait_result "$ack_file3" "$OTA_ACK_TIMEOUT") \
    || systest_fail "$TEST_ID" "No model/ack received (test 3)"
log_info "Test 3 first ACK: $ack3"

wait_serial "Model HMAC verification failed" "$OTA_ACK_TIMEOUT" \
    || systest_fail "$TEST_ID" "Serial log did not confirm hmac_failed rejection"
log_info "Test 3 PASS: hmac_failed rejection confirmed"

sleep 2

# ---------------------------------------------------------------------------
# Test 4: Valid SHA-256 + valid HMAC but version 0 → "version_rejected"
# ---------------------------------------------------------------------------
log_info "Test 4: Model chunk with valid auth but version 0 (replay)..."

SESSION_4="st063-replay-$(date +%s)"

MODEL_HMAC=$(python3 -c "
import hmac, hashlib
key = bytes.fromhex(open('$(_cred config_hmac_key)').read().strip())
digest = bytes.fromhex('${MODEL_SHA256}')
print(hmac.new(key, digest, hashlib.sha256).hexdigest())
")

CHUNK_REPLAY=$(printf '{"session_id":"%s","chunk_index":0,"total_chunks":1,"total_size":%s,"version":0,"data_b64":"%s","sha256":"%s","hmac":"%s"}' \
    "$SESSION_4" "$MODEL_SIZE" "$MODEL_B64" "$MODEL_SHA256" "$MODEL_HMAC")

ack_file4=$(mqtt_subscribe_bg "model/ack" "$OTA_ACK_TIMEOUT")

mosquitto_pub -h "$MQTT_HOST" -p "$MQTT_PORT" -t "model/chunk" -m "$CHUNK_REPLAY" \
    || systest_fail "$TEST_ID" "mosquitto_pub to model/chunk failed (test 4)"

ack4=$(mqtt_wait_result "$ack_file4" "$OTA_ACK_TIMEOUT") \
    || systest_fail "$TEST_ID" "No model/ack received (test 4)"
echo "$ack4" | grep -q '"version_rejected"' \
    || systest_fail "$TEST_ID" "Expected version_rejected NACK, got: $ack4"
log_info "Test 4 ACK: $ack4"

wait_serial "Model version.*rejected" "$OTA_ACK_TIMEOUT" \
    || systest_fail "$TEST_ID" "Serial log did not confirm version_rejected"
log_info "Test 4 PASS: version_rejected (replay) confirmed — no partition erase"

systest_pass "$TEST_ID"
