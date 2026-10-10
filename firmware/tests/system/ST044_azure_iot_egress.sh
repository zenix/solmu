#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST044 — mqtt_sub → azure_iot egress (SAS token auth via ATECC slot 1)
#
# Publishes {"value":44} on the MQTT ingress; the device forwards it via
# azure_iot egress (HTTPS POST) to a local mock server impersonating Azure
# IoT Hub.  Verifies:
#   1. Body arrives at /devices/{device_id}/messages/events
#   2. Authorization header has valid SharedAccessSignature format
#   3. If .azure_slot1_key exists, HMAC signature is fully verified
#
# Flash only (needs ATECC608B slot 1 for HMAC-SHA256).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST044"
INGRESS="gw/st044/in"

teardown() { systest_teardown; }
trap teardown EXIT

body_file=$(start_azure_mock)
headers_file="${body_file}.headers"
log_info "Azure IoT Hub mock ready, body file: $body_file"

systest_setup "ST044_azure_iot_egress.json"

mqtt_publish "$INGRESS" '{"value":44}'

# Wait up to 15 s for data to appear in the mock body file
log_info "Waiting for Azure IoT Hub mock to receive data..."
elapsed=0
while [ "$elapsed" -lt 15 ]; do
    if [ -s "$body_file" ]; then
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done

if [ ! -s "$body_file" ]; then
    systest_fail "$TEST_ID" "No data received by Azure IoT Hub mock (port $AZURE_MOCK_PORT) within 15s"
fi

received=$(cat "$body_file")
log_info "Azure mock received body: $received"

echo "$received" | grep -q "44" \
    || systest_fail "$TEST_ID" "Expected value 44 in Azure egress body: $received"

# Verify SAS token was sent in Authorization header
log_info "Verifying SAS token in Authorization header..."
if [ ! -s "$headers_file" ]; then
    systest_fail "$TEST_ID" "No headers file recorded by Azure mock"
fi

grep -qi "Authorization:.*SharedAccessSignature" "$headers_file" \
    || systest_fail "$TEST_ID" "Expected SharedAccessSignature in Authorization header"

log_info "SAS token present in Authorization header."

# Check mock server log for HMAC verification result (if key file was available)
if [ -f "$(_cred azure_slot1_key)" ]; then
    if grep -q "HMAC signature verified" "${SYSTEST_TMP}/azure_mock.log" 2>/dev/null; then
        log_info "HMAC-SHA256 signature fully verified by mock server."
    elif grep -q "HMAC signature mismatch" "${SYSTEST_TMP}/azure_mock.log" 2>/dev/null; then
        systest_fail "$TEST_ID" "HMAC signature mismatch (check SAS token signing)"
    fi
fi

systest_pass "$TEST_ID"
