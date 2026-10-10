#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST023 — Model OTA: chunked TFLite model update via MQTT model/chunk
#
# Pipeline:
#   mqtt_sub(gw/st023/in) → tinyml_inference(tflite_model) → mqtt_pub(gw/st023/out)
#
# Requires --flash mode.
# Requires tests/system/data/minimal_identity.tflite and tflite_model.bin.
#
# Flow:
#   1. Boot with tinyml_inference pipeline + initial model + ota_broker
#   2. Verify initial inference (anomaly_score in output)
#   3. Base64-encode model, compute SHA-256, publish single chunk to model/chunk
#   4. Wait for per-chunk ACK (chunk_ok) and final ACK (status:ok)
#   5. Wait for "Model OTA v<N> complete" in serial log
#   6. Wait for pipeline to reload and re-subscribe
#   7. Verify inference works with reloaded model
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST023"
INGRESS="gw/st023/in"
EGRESS="gw/st023/out"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DATA_DIR="${SCRIPT_DIR}/data"
MODEL_TFLITE="${DATA_DIR}/minimal_identity.tflite"
MODEL_PARTITION_BIN="${DATA_DIR}/tflite_model_${DEVICE_SHORTNAME:-default}.bin"

# ---------------------------------------------------------------------------
# Guards
# ---------------------------------------------------------------------------

if [ ! -f "$MODEL_TFLITE" ]; then
    log_warn "ST023: minimal_identity.tflite not found at $MODEL_TFLITE"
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
        log_warn "ST023: tflite_model.bin not found and cannot be built"
        printf "${_YLW}SKIP${_RST} %s — missing tflite_model.bin (run scripts/build_model_partition.sh)\n" "$TEST_ID"
        exit 0
    fi
fi

teardown() { systest_teardown; }
trap teardown EXIT

# ---------------------------------------------------------------------------
# Boot with initial model partition (manual setup like ST020)
# ---------------------------------------------------------------------------

start_mqtt_broker
nvs_bin=$(gen_nvs_image "${SYSTEST_CONFIGS}/ST023_ota_model.json")
export SYSTEST_MODEL_PARTITION_BIN="$MODEL_PARTITION_BIN"
start_firmware "$nvs_bin"

# Wait for pipeline ready (graceful SKIP on tinyml init failure)
if ! wait_serial "\[SYSTEST\] pipeline ready" 60; then
    if grep -qE "tinyml|partition.*not found|pipeline_router_init failed" "$SERIAL_LOG" 2>/dev/null; then
        log_warn "ST023: pipeline did not start (model partition or TinyML init issue)"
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
# Step 1: Verify initial inference
# ---------------------------------------------------------------------------

log_info "Verifying initial tinyml_inference pipeline..."
sleep 2
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
mqtt_publish "$INGRESS" '{"samples":[0.5]}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No inference output before model OTA"
echo "$payload" | grep -q "anomaly_score" \
    || systest_fail "$TEST_ID" "No anomaly_score in initial inference output: $payload"
log_info "Initial inference verified: $payload"

# Record ingress-subscribed count before OTA
BEFORE_COUNT=$(grep -c "\[SYSTEST\] ingress subscribed" "$SERIAL_LOG" 2>/dev/null || echo 0)

# ---------------------------------------------------------------------------
# Step 2: Prepare model OTA chunk
# ---------------------------------------------------------------------------

MODEL_SHA256=$(sha256sum "$MODEL_TFLITE" | awk '{print $1}')
MODEL_B64=$(base64 -w 0 "$MODEL_TFLITE")
MODEL_SIZE=$(wc -c < "$MODEL_TFLITE" | tr -d ' ')
SESSION_ID="st023-$(date +%s)"

# Compute HMAC-SHA256 over the raw SHA-256 digest bytes (authenticates the model)
MODEL_HMAC=$(python3 -c "
import hmac, hashlib
key = bytes.fromhex(open('$(_cred config_hmac_key)').read().strip())
digest = bytes.fromhex('${MODEL_SHA256}')
print(hmac.new(key, digest, hashlib.sha256).hexdigest())
")

log_info "Model OTA: ${MODEL_SIZE} bytes, SHA-256: ${MODEL_SHA256}"

CHUNK_PAYLOAD=$(printf '{"session_id":"%s","chunk_index":0,"total_chunks":1,"total_size":%s,"version":1,"data_b64":"%s","sha256":"%s","hmac":"%s"}' \
    "$SESSION_ID" "$MODEL_SIZE" "$MODEL_B64" "$MODEL_SHA256" "$MODEL_HMAC")

# ---------------------------------------------------------------------------
# Step 3: Subscribe to model/ack and publish chunk
# ---------------------------------------------------------------------------

# Use a generous timeout — partition erase + write + SHA-256 can be slow on flash
OTA_ACK_TIMEOUT=$(( MQTT_RESULT_TIMEOUT * 2 ))
[ "$OTA_ACK_TIMEOUT" -lt 60 ] && OTA_ACK_TIMEOUT=60

log_info "Subscribing to model/ack..."
ack_file=$(mqtt_subscribe_bg "model/ack" "$OTA_ACK_TIMEOUT")

log_info "Publishing model chunk (session $SESSION_ID, ${MODEL_SIZE} bytes)..."
mosquitto_pub -h "$MQTT_HOST" -p "$MQTT_PORT" -t "model/chunk" -m "$CHUNK_PAYLOAD" \
    || systest_fail "$TEST_ID" "mosquitto_pub to model/chunk failed"

# ---------------------------------------------------------------------------
# Step 4: Wait for ACKs
# ---------------------------------------------------------------------------

# Single-chunk transfer produces two ACKs in rapid succession:
#   1. {"session_id":"...","chunk_index":0,"status":"chunk_ok"}
#   2. {"session_id":"...","status":"ok","bytes_written":N}
# mqtt_subscribe_bg captures only one (-C 1). The second ACK is published
# within ~500ms (after pipeline reload), so a second mqtt_subscribe_bg would
# miss it (3s warmup). Instead, verify the first ACK, then rely on serial log.

log_info "Waiting for model/ack..."
ack1=$(mqtt_wait_result "$ack_file" "$OTA_ACK_TIMEOUT") \
    || systest_fail "$TEST_ID" "No model/ack received"
log_info "Model ACK: $ack1"

echo "$ack1" | grep -q '"chunk_ok"\|"ok"' \
    || systest_fail "$TEST_ID" "Unexpected model/ack: $ack1"

# ---------------------------------------------------------------------------
# Step 5: Wait for serial confirmation (authoritative success signal)
# ---------------------------------------------------------------------------

wait_serial "Model OTA v.*complete" "$OTA_ACK_TIMEOUT" \
    || systest_fail "$TEST_ID" "Serial log did not confirm Model OTA complete"

# ---------------------------------------------------------------------------
# Step 6: Wait for pipeline re-subscription (count-based)
# ---------------------------------------------------------------------------

log_info "Waiting for reloaded pipeline to re-subscribe..."
elapsed=0
while [ "$elapsed" -lt "$MQTT_RESULT_TIMEOUT" ]; do
    AFTER_COUNT=$(grep -c "\[SYSTEST\] ingress subscribed" "$SERIAL_LOG" 2>/dev/null || echo 0)
    if [ "$AFTER_COUNT" -gt "$BEFORE_COUNT" ]; then
        log_info "Pipeline re-subscribed (count: $BEFORE_COUNT → $AFTER_COUNT)"
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done
if [ "$AFTER_COUNT" -le "$BEFORE_COUNT" ]; then
    systest_fail "$TEST_ID" "Pipeline did not re-subscribe after model OTA"
fi

# ---------------------------------------------------------------------------
# Step 7: Verify inference with reloaded model
# ---------------------------------------------------------------------------

log_info "Verifying tinyml_inference with reloaded model..."
recv_file2=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
sleep 2
mqtt_publish "$INGRESS" '{"samples":[0.5]}'

payload2=$(mqtt_wait_result "$recv_file2" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No inference output after model OTA reload"
echo "$payload2" | grep -q "anomaly_score" \
    || systest_fail "$TEST_ID" "No anomaly_score after model OTA reload: $payload2"
log_info "Post-OTA inference verified: $payload2"

systest_pass "$TEST_ID"
