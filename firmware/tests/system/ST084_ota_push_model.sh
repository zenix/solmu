#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST084 — Model OTA Push via HTTPS POST
#
# Requires --flash mode.
# Requires tests/system/data/minimal_identity.tflite and tflite_model.bin.
#
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST084"
INGRESS="gw/st084/in"
EGRESS="gw/st084/out"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DATA_DIR="${SCRIPT_DIR}/data"
MODEL_TFLITE="${DATA_DIR}/minimal_identity.tflite"
MODEL_PARTITION_BIN="${DATA_DIR}/tflite_model_${DEVICE_SHORTNAME:-default}.bin"

if [ ! -f "$MODEL_TFLITE" ]; then
    printf "${_YLW:-}SKIP${_RST:-} %s — missing minimal_identity.tflite\n" "$TEST_ID"
    exit 0
fi
if [ ! -f "$(_cred config_hmac_key)" ]; then
    printf "${_YLW:-}SKIP${_RST:-} %s — missing .config_hmac_key\n" "$TEST_ID"
    exit 0
fi

if [ ! -f "$MODEL_PARTITION_BIN" ]; then
    if [ -f "${SCRIPT_DIR}/scripts/build_model_partition.sh" ]; then
        MODEL_PARTITION_BIN=$(bash "${SCRIPT_DIR}/scripts/build_model_partition.sh")
    else
        printf "${_YLW:-}SKIP${_RST:-} %s — missing tflite_model.bin\n" "$TEST_ID"
        exit 0
    fi
fi

teardown() { systest_teardown; }
trap teardown EXIT

start_mqtt_broker
nvs_bin=$(gen_nvs_image "${SYSTEST_CONFIGS}/ST084_ota_push_model.json")
export SYSTEST_MODEL_PARTITION_BIN="$MODEL_PARTITION_BIN"
start_firmware "$nvs_bin"

if ! wait_serial "\[SYSTEST\] pipeline ready" 60; then
    systest_fail "$TEST_ID" "Pipeline did not become ready"
fi

wait_serial "OTA push server started on port 8081 \(HTTP\)" 60 \
    || systest_fail "$TEST_ID" "OTA push server did not start"

DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

log_info "Verifying initial tinyml_inference pipeline..."
sleep 2
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
mqtt_publish "$INGRESS" '{"samples":[0.5]}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No inference output before model OTA"
echo "$payload" | grep -q "anomaly_score" \
    || systest_fail "$TEST_ID" "No anomaly_score in initial inference output: $payload"
log_info "Initial inference verified: $payload"

BEFORE_COUNT=$(grep -c "\[SYSTEST\] ingress subscribed" "$SERIAL_LOG" 2>/dev/null || echo 0)

# Prepare model OTA
MODEL_SHA256=$(sha256sum "$MODEL_TFLITE" | awk '{print $1}')
MODEL_SIZE=$(wc -c < "$MODEL_TFLITE" | tr -d ' ')

MODEL_HMAC=$(python3 -c "
import hmac, hashlib
key = bytes.fromhex(open('$(_cred config_hmac_key)').read().strip())
digest = bytes.fromhex('${MODEL_SHA256}')
print(hmac.new(key, digest, hashlib.sha256).hexdigest())
")

log_info "Pushing Model to gateway via HTTP..."
HTTP_CODE=$(curl -k -s -o /dev/null -w "%{http_code}" -X POST \
    -H "X-HMAC: $MODEL_HMAC" \
    -H "Content-Type: application/octet-stream" \
    --data-binary @"$MODEL_TFLITE" \
    "http://${DEVICE_IP}:8081/ota/model") || true

if [ "$HTTP_CODE" != "200" ]; then
    systest_fail "$TEST_ID" "curl push failed with HTTP code $HTTP_CODE"
fi
log_info "Push successful, HTTP 200 OK received"

wait_serial "Model write successful\. Reloading pipeline" 60 \
    || systest_fail "$TEST_ID" "Did not see Model write successful in serial log"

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
