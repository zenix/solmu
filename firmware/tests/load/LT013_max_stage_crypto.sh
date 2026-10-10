#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT013 — Max stage depth with ATECC608B crypto (6 stages):
#   mqtt_sub → deduplicate → range_check → unit_convert → enrich_metadata
#            → json_map → sign_payload → mqtt_pub
# Worst-case per-message latency. ATECC dominates. Send at 3 msg/s.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT013"
INGRESS_TOPIC="gw/lt013/in"
EGRESS_TOPIC="gw/lt013/out"
RATE="${LT013_RATE:-3}"  # low rate for ATECC608B pipeline

trap loadtest_teardown EXIT

loadtest_setup "LT013_max_stage_crypto.json" "$TEST_ID"
wait_firmware_ready

run_warmup "$INGRESS_TOPIC" 1 "$LOAD_WARMUP_S"
run_load_phase "$INGRESS_TOPIC" "$EGRESS_TOPIC" "$RATE" "$LOAD_DURATION_S" "sustained"
compute_metrics "sustained"
validate_load_results "sustained" 20 || loadtest_fail "$TEST_ID" "result validation failed"
log_warn "LT013: 6-stage pipeline with ATECC608B sign_payload — expect highest latency"
loadtest_pass "$TEST_ID"
