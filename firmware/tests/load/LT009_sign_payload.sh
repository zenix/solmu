#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT009 — mqtt_sub → sign_payload → mqtt_pub
# ATECC608B ECDSA P-256 signing (I2C-bound, ~300-700ms per operation).
# Uses low send rate (3 msg/s) to observe actual crypto latency
# without immediate pool exhaustion obscuring the measurement.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT009"
INGRESS_TOPIC="gw/lt009/in"
EGRESS_TOPIC="gw/lt009/out"
RATE="${LT009_RATE:-3}"  # low rate for ATECC608B

trap loadtest_teardown EXIT

loadtest_setup "LT009_sign_payload.json" "$TEST_ID"
wait_firmware_ready

run_warmup "$INGRESS_TOPIC" 1 "$LOAD_WARMUP_S"
run_load_phase "$INGRESS_TOPIC" "$EGRESS_TOPIC" "$RATE" "$LOAD_DURATION_S" "sustained"
compute_metrics "sustained"
validate_load_results "sustained" 20 || loadtest_fail "$TEST_ID" "result validation failed"
log_warn "LT009 (ATECC608B): expect high latency (300-700ms/op) and possible pool saturation"
loadtest_pass "$TEST_ID"
