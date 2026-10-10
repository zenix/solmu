#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT016 — Ramp to exhaustion: mqtt_sub → mqtt_pub (no stages)
# Starts at LOAD_RAMP_START msg/s, increases by LOAD_RAMP_STEP every
# LOAD_RAMP_STEP_S seconds, up to LOAD_RAMP_MAX.
# Finds the breaking point where DLQ entries appear and loss rate climbs.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT016"
INGRESS_TOPIC="gw/lt016/in"
EGRESS_TOPIC="gw/lt016/out"

trap loadtest_teardown EXIT

loadtest_setup "LT016_ramp_to_exhaustion.json" "$TEST_ID"
wait_firmware_ready

# Warmup at start rate
run_warmup "$INGRESS_TOPIC" "$LOAD_RAMP_START" "$LOAD_WARMUP_S"

# Run ramp phase
run_ramp_phase "$INGRESS_TOPIC" "$EGRESS_TOPIC" "ramp"

# Compute ramp-specific metrics
compute_metrics "ramp" \
    --ramp-mode \
    --ramp-step-duration "$LOAD_RAMP_STEP_S" \
    --ramp-start "$LOAD_RAMP_START" \
    --ramp-step "$LOAD_RAMP_STEP"
# Ramp test: loss at high rates is expected; just verify something was received
validate_load_results "ramp" 95 || loadtest_fail "$TEST_ID" "result validation failed"
loadtest_pass "$TEST_ID"
