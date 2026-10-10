#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST073 — mtconnect(mode=current, data_items=["SpindleSpeed"]) → mqtt_pub
# The device polls a mock MTConnect agent every 2 s in /current mode.
# The host subscribes to the MQTT egress topic and verifies that a
# SpindleSpeed data item arrives with the expected value.
#
# Requires device→host HTTP reachability (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST073"
EGRESS="gw/st073/out"

teardown() { systest_teardown; }
trap teardown EXIT

# Start mock MTConnect agent on the HTTP_SERVER_PORT
log_info "Starting MTConnect mock agent on port $HTTP_SERVER_PORT..."
python3 "${SCRIPT_DIR}/mtconnect_mock_agent.py" "$HTTP_SERVER_PORT" \
    >"${SYSTEST_TMP}/mtconnect_mock.log" 2>&1 &
HTTP_SERVER_PID=$!
sleep 1
if ! kill -0 "$HTTP_SERVER_PID" 2>/dev/null; then
    systest_fail "$TEST_ID" "Failed to start MTConnect mock agent"
fi
log_info "MTConnect mock agent started (pid $HTTP_SERVER_PID)"

start_mqtt_broker

local_nvs_bin=$(gen_nvs_image "${SYSTEST_CONFIGS}/ST073_mtconnect_current.json")
start_firmware "$local_nvs_bin"
wait_firmware_ready

recv_file=$(mqtt_subscribe_bg "$EGRESS" 20)
# The device polls every 2 s; wait up to 20 s for the first message.
payload=$(mqtt_wait_result "$recv_file" 20) \
    || systest_fail "$TEST_ID" "No MQTT egress message from mtconnect within 20s"

echo "$payload" | grep -q '"n":"SpindleSpeed"' \
    || systest_fail "$TEST_ID" "Expected SpindleSpeed in payload: $payload"

echo "$payload" | grep -q '"v":"12000"' \
    || systest_fail "$TEST_ID" "Expected value 12000 in payload: $payload"

systest_pass "$TEST_ID"
