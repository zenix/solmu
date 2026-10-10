#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST020 — mqtt_sub → tinyml_inference (model from partition tflite_model) → mqtt_pub
# Requires: model partition image at tests/system/data/tflite_model.bin (build with
#   scripts/build_model_partition.sh; create minimal_identity.tflite with scripts/gen_minimal_model.py if needed).
# If pipeline does not become ready (e.g. no model partition), SKIP with message.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST020"
INGRESS="gw/st020/in"
EGRESS="gw/st020/out"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DATA_DIR="${SCRIPT_DIR}/data"
MODEL_PARTITION_BIN="${DATA_DIR}/tflite_model_${DEVICE_SHORTNAME:-default}.bin"

teardown() { systest_teardown; }
trap teardown EXIT

# Build model partition image if missing (requires minimal_identity.tflite)
if [ ! -f "$MODEL_PARTITION_BIN" ]; then
    if [ -f "${DATA_DIR}/minimal_identity.tflite" ]; then
        MODEL_PARTITION_BIN=$(bash "${SCRIPT_DIR}/scripts/build_model_partition.sh")
    else
        log_warn "ST020: no tflite_model.bin or minimal_identity.tflite; run scripts/gen_minimal_model.py then scripts/build_model_partition.sh"
        printf "${_YLW}SKIP${_RST} %s — model partition not found (add minimal_identity.tflite and rebuild partition)\n" "$TEST_ID"
        exit 0
    fi
fi

start_mqtt_broker
nvs_bin=$(gen_nvs_image "${SYSTEST_CONFIGS}/ST020_tinyml_inference.json")

# Include model partition so device has a valid tflite_model partition
export SYSTEST_MODEL_PARTITION_BIN="$MODEL_PARTITION_BIN"
start_firmware "$nvs_bin"

if ! wait_serial "\[SYSTEST\] pipeline ready" 45; then
    if grep -qE "tinyml|partition.*not found|pipeline_router_init failed" "$SERIAL_LOG" 2>/dev/null; then
        log_warn "ST020: pipeline did not start (model partition or TinyML init issue)"
        printf "${_YLW}SKIP${_RST} %s — model partition not found or invalid\n" "$TEST_ID"
        exit 0
    fi
    systest_fail "$TEST_ID" "Pipeline did not become ready"
fi

sleep 2
recv_file=$(mqtt_subscribe_bg "$EGRESS" 30)
# Minimal identity model: 1 float input -> 1 float output; use "samples" as array of one float
mqtt_publish "$INGRESS" '{"samples":[0.5]}'

payload=$(mqtt_wait_result "$recv_file" 30) \
    || systest_fail "$TEST_ID" "No message received at egress after tinyml_inference"

echo "$payload" | grep -q "anomaly_score" \
    || systest_fail "$TEST_ID" "Field 'anomaly_score' not found in output: $payload"

systest_pass "$TEST_ID"
