#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT007 — mqtt_sub → rate_limit (10 tok/s) → mqtt_pub
# Sends at 20 msg/s into a 10 tok/s bucket. Expects ~50% DLQ.
# Validates that effective egress rate matches configured token rate.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT007"
INGRESS_TOPIC="gw/lt007/in"
EGRESS_TOPIC="gw/lt007/out"
SEND_RATE=20
CONFIGURED_RATE=10

trap loadtest_teardown EXIT

loadtest_setup "LT007_rate_limit.json" "$TEST_ID"
wait_firmware_ready

run_warmup "$INGRESS_TOPIC" 2 "$LOAD_WARMUP_S"
run_load_phase "$INGRESS_TOPIC" "$EGRESS_TOPIC" "$SEND_RATE" "$LOAD_DURATION_S" "sustained"
compute_metrics "sustained" --check-egress-rate "$CONFIGURED_RATE" --tolerance 0.30
# ~50% loss expected (20 msg/s into 10 tok/s bucket), allow up to 70%
validate_load_results "sustained" 70 || loadtest_fail "$TEST_ID" "result validation failed"
loadtest_pass "$TEST_ID"
