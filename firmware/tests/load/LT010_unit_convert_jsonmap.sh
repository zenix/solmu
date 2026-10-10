#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT010 — mqtt_sub → unit_convert + json_map → mqtt_pub
# Chained lightweight transforms (linear math + JSON field rename).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT010"
INGRESS_TOPIC="gw/lt010/in"
EGRESS_TOPIC="gw/lt010/out"
RATE="${LOAD_RATE_MSG_S}"

trap loadtest_teardown EXIT

loadtest_setup "LT010_unit_convert_jsonmap.json" "$TEST_ID"
wait_firmware_ready

run_warmup "$INGRESS_TOPIC" 2 "$LOAD_WARMUP_S"
run_load_phase "$INGRESS_TOPIC" "$EGRESS_TOPIC" "$RATE" "$LOAD_DURATION_S" "sustained"
compute_metrics "sustained"
validate_load_results "sustained" || loadtest_fail "$TEST_ID" "result validation failed"
loadtest_pass "$TEST_ID"
