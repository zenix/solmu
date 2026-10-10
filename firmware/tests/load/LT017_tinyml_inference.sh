#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT017 — mqtt_sub → tinyml_inference (minimal_identity model) → mqtt_pub
# Measures TensorFlow Lite Micro inference overhead per message.
# Requires model partition: tests/system/data/tflite_model.bin
# (build with scripts/build_model_partition.sh if missing).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT017"
INGRESS_TOPIC="gw/lt017/in"
EGRESS_TOPIC="gw/lt017/out"
RATE="${LOAD_RATE_MSG_S}"

# Locate model partition binary
SYSTEST_DATA="${SYSTEST_DIR}/data"
MODEL_PARTITION_BIN="${SYSTEST_DATA}/tflite_model.bin"

if [ ! -f "$MODEL_PARTITION_BIN" ]; then
    # Try to build from .tflite source
    if [ -f "${SYSTEST_DATA}/minimal_identity.tflite" ]; then
        log_info "Building model partition from minimal_identity.tflite..."
        MODEL_PARTITION_BIN=$(bash "${REPO_ROOT}/iotesp32/scripts/build_model_partition.sh") \
            || true
    fi
    if [ ! -f "$MODEL_PARTITION_BIN" ]; then
        printf "${_YLW}SKIP${_RST} %s — tflite_model.bin not found (run scripts/build_model_partition.sh)\n" "$TEST_ID"
        exit 0
    fi
fi

export SYSTEST_MODEL_PARTITION_BIN="$MODEL_PARTITION_BIN"

trap loadtest_teardown EXIT

loadtest_setup "LT017_tinyml_inference.json" "$TEST_ID"
wait_firmware_ready

run_warmup "$INGRESS_TOPIC" 2 "$LOAD_WARMUP_S"
run_load_phase "$INGRESS_TOPIC" "$EGRESS_TOPIC" "$RATE" "$LOAD_DURATION_S" "sustained"
compute_metrics "sustained"
validate_load_results "sustained" || loadtest_fail "$TEST_ID" "result validation failed"
loadtest_pass "$TEST_ID"
