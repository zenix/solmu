#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT022 — MQTT Subscribe with userpass catch-all device attribution
#
# Verifies throughput with a "userpass" auth entry acting as catch-all
# device attribution. The broker is anonymous (no credentials) —
# the userpass entry only provides device_id for message attribution.
# Performance should match LT001 since no credential verification occurs.
#
# Pass criteria: max 5% message loss (same as LT001/LT020).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT022"
INGRESS_TOPIC="gw/lt022/in"
EGRESS_TOPIC="gw/lt022/out"
RATE="${LOAD_RATE_MSG_S}"

trap loadtest_teardown EXIT

# Anonymous broker — no credentials needed
start_mqtt_broker

loadtest_setup "LT022_mqtt_sub_auth_userpass.json" "$TEST_ID"

run_warmup "$INGRESS_TOPIC" 2 "$LOAD_WARMUP_S"
run_load_phase "$INGRESS_TOPIC" "$EGRESS_TOPIC" "$RATE" "$LOAD_DURATION_S" "sustained"
compute_metrics "sustained"
validate_load_results "sustained" || loadtest_fail "$TEST_ID" "result validation failed"
loadtest_pass "$TEST_ID"
