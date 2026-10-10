#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT001 — mqtt_sub → mqtt_pub baseline (no stages)
# Measures raw MQTT passthrough throughput and latency ceiling.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT001"
INGRESS_TOPIC="gw/lt001/in"
EGRESS_TOPIC="gw/lt001/out"
RATE="${LOAD_RATE_MSG_S}"

trap loadtest_teardown EXIT

loadtest_setup "LT001_baseline_mqtt.json" "$TEST_ID"
wait_firmware_ready

run_warmup "$INGRESS_TOPIC" 2 "$LOAD_WARMUP_S"
run_load_phase "$INGRESS_TOPIC" "$EGRESS_TOPIC" "$RATE" "$LOAD_DURATION_S" "sustained"
compute_metrics "sustained"
validate_load_results "sustained" || loadtest_fail "$TEST_ID" "result validation failed"
loadtest_pass "$TEST_ID"
