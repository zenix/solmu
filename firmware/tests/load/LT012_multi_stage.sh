#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT012 — Realistic 5-stage pipeline:
#   mqtt_sub → deduplicate → range_check → unit_convert → enrich_metadata → json_map → mqtt_pub
# All stages are software-only (no ATECC). Measures cumulative stage overhead.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT012"
INGRESS_TOPIC="gw/lt012/in"
EGRESS_TOPIC="gw/lt012/out"
RATE="${LOAD_RATE_MSG_S}"

trap loadtest_teardown EXIT

loadtest_setup "LT012_multi_stage.json" "$TEST_ID"
wait_firmware_ready

run_warmup "$INGRESS_TOPIC" 2 "$LOAD_WARMUP_S"
run_load_phase "$INGRESS_TOPIC" "$EGRESS_TOPIC" "$RATE" "$LOAD_DURATION_S" "sustained"
compute_metrics "sustained"
validate_load_results "sustained" || loadtest_fail "$TEST_ID" "result validation failed"
loadtest_pass "$TEST_ID"
