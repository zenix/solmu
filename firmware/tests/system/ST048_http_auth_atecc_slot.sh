#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST048 — http_listen(atecc_slot=4): HMAC-signed request via ATECC hardware slot
#
# Same auth flow as ST032, but the device config uses "atecc_slot": 4 instead
# of "psk_hex". The firmware routes the HMAC computation to ATECC608B slot 4
# instead of doing software HMAC with a stored key.
#
# This test validates that the per-device atecc_slot routing works on real
# hardware. It only runs in --flash mode (ATECC requires real hardware).
#
# Requires .psk_key file with slot 4 key hex (same as ST032-ST034).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST048"
EGRESS="gw/st048/out"

# ATECC is only present on real hardware — requires --flash mode
if [ "${RUN_MODE:-flash}" != "flash" ]; then
    printf "${_YLW}SKIP${_RST} %s — requires --flash mode (ATECC hardware)\n" "$TEST_ID"
    exit 0
fi

PSK_KEY_FILE="$(_cred psk_key)"
if [ ! -f "$PSK_KEY_FILE" ]; then
    log_warn "ST048 requires .psk_key (ATECC slot 4 key hex)."
    printf "${_YLW}SKIP${_RST} %s — missing .psk_key file\n" "$TEST_ID"
    exit 0
fi

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST048_http_auth_atecc_slot.json"

log_info "Waiting for device IP in serial log..."
if ! wait_serial "ip:" 30 2>/dev/null; then
    log_warn "Device IP not found in serial log"
fi
DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

wait_for_device_port "$DEVICE_IP" 8082 \
    || systest_fail "$TEST_ID" "Device http_listen port 8082 not reachable"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

# Compute HMAC-signed request using the ATECC slot 4 key.
# The test host computes HMAC in software (hmac_tool.py) with the same key.
# The device computes HMAC via ATECC hardware slot 4.
TIMESTAMP=$(date +%s)
SIG=$(python3 "${SCRIPT_DIR}/hmac_tool.py" "${TIMESTAMP}/data")

log_info "POSTing with HMAC-signed auth (atecc_slot=4, ts=${TIMESTAMP})..."
http_code=$(curl -s -o /dev/null -w '%{http_code}' \
    -X POST "http://${DEVICE_IP}:8082/data" \
    -H "Content-Type: application/json" \
    -H "X-Device-Id: sensor_atecc" \
    -H "X-Device-Timestamp: ${TIMESTAMP}" \
    -H "X-Device-Signature: ${SIG}" \
    -d '{"value":35}' \
    --max-time 15) \
    || systest_fail "$TEST_ID" "curl failed"

[ "$http_code" = "200" ] \
    || systest_fail "$TEST_ID" "Expected HTTP 200, got $http_code"

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No MQTT egress message after HMAC-signed POST"

echo "$payload" | grep -q "35" \
    || systest_fail "$TEST_ID" "Expected value 35 in egress payload: $payload"

systest_pass "$TEST_ID"
