#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT020 — MQTT with username/password auth
#
# Baseline: LT001 (unauthenticated MQTT passthrough).
# Measures throughput/latency overhead of MQTT CONNECT authentication.
# Auth only affects the CONNECT handshake, not per-message overhead,
# so performance should be comparable to LT001.
#
# Pass criteria: max 5% message loss (same as LT001).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT020"
INGRESS_TOPIC="gw/lt020/in"
EGRESS_TOPIC="gw/lt020/out"
RATE="${LOAD_RATE_MSG_S}"
MQTT_USER="loaduser"
MQTT_PASS="loadpass"

trap loadtest_teardown EXIT

# Start auth-protected broker before loadtest_setup
start_mqtt_broker_with_auth "$MQTT_USER" "$MQTT_PASS"

# Set auth env vars so sender/receiver also authenticate
export LOAD_MQTT_USER="$MQTT_USER"
export LOAD_MQTT_PASS="$MQTT_PASS"
export LOAD_CUSTOM_BROKER=1

loadtest_setup "LT020_mqtt_auth_userpass.json" "$TEST_ID"

run_warmup "$INGRESS_TOPIC" 2 "$LOAD_WARMUP_S"
run_load_phase "$INGRESS_TOPIC" "$EGRESS_TOPIC" "$RATE" "$LOAD_DURATION_S" "sustained"
compute_metrics "sustained"
validate_load_results "sustained" || loadtest_fail "$TEST_ID" "result validation failed"
loadtest_pass "$TEST_ID"
