#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT005 — mqtt_sub → range_check → mqtt_pub
# Lightweight filter. All messages pass (value in [0,100]).
# Measures filter dispatch overhead with minimal CPU work.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT005"
INGRESS_TOPIC="gw/lt005/in"
EGRESS_TOPIC="gw/lt005/out"
RATE="${LOAD_RATE_MSG_S}"

trap loadtest_teardown EXIT

loadtest_setup "LT005_range_check.json" "$TEST_ID"
wait_firmware_ready

run_warmup "$INGRESS_TOPIC" 2 "$LOAD_WARMUP_S"
run_load_phase "$INGRESS_TOPIC" "$EGRESS_TOPIC" "$RATE" "$LOAD_DURATION_S" "sustained"
compute_metrics "sustained"
validate_load_results "sustained" || loadtest_fail "$TEST_ID" "result validation failed"
loadtest_pass "$TEST_ID"
