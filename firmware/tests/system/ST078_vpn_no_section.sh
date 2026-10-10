#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST078 — VPN absent: no wireguard section in config
#
# Boots with a standard config that has no "wireguard" key.
# VPN should log "No 'wireguard' section — VPN disabled" and
# pipelines should start without any VPN delay.
#
# Requires serial console access (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST078"
INGRESS="gw/st078/in"
EGRESS="gw/st078/out"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST078_vpn_no_section.json"

# ---------------------------------------------------------------------------
# Step 1: Confirm VPN disabled due to missing section
# ---------------------------------------------------------------------------
log_info "Step 1: Checking serial for VPN disabled log..."
wait_serial "No 'wireguard' section.*VPN disabled" "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "VPN 'no section' log not seen"
log_info "VPN correctly skipped — no wireguard section."

# ---------------------------------------------------------------------------
# Step 2: Pipeline works normally
# ---------------------------------------------------------------------------
log_info "Step 2: Verifying pipeline operation..."
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"value":78}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message on egress"
echo "$payload" | grep -q "78" \
    || systest_fail "$TEST_ID" "Expected value 78, got: $payload"
log_info "Pipeline operational without VPN."

systest_pass "$TEST_ID"
