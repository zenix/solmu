#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST079 — VPN bad config: wireguard section with missing private_key
#
# Boots with a wireguard section that is missing the required "private_key"
# field. VPN init should fail gracefully and log a warning. Pipelines
# should still start normally.
#
# Requires serial console access (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST079"
INGRESS="gw/st079/in"
EGRESS="gw/st079/out"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST079_vpn_bad_config.json"

# ---------------------------------------------------------------------------
# Step 1: Confirm VPN init failed gracefully
# ---------------------------------------------------------------------------
log_info "Step 1: Checking serial for VPN init failure log..."
wait_serial "VPN init failed|Missing or empty 'private_key'" "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "VPN init failure log not seen"
log_info "VPN init correctly failed for bad config."

# ---------------------------------------------------------------------------
# Step 2: Pipeline still starts and works
# ---------------------------------------------------------------------------
log_info "Step 2: Verifying pipeline starts despite VPN init failure..."
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"value":79}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message on egress — pipeline did not start after VPN failure"
echo "$payload" | grep -q "79" \
    || systest_fail "$TEST_ID" "Expected value 79, got: $payload"
log_info "Pipeline operational despite VPN init failure."

systest_pass "$TEST_ID"
