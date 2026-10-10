#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST032 — http_listen(device_auth=true): HMAC-signed request → 200
#
# Production-like auth: PSK never travels on the wire.
# Sends X-Device-Signature = hex(HMAC-SHA256(psk, timestamp + uri))
# with X-Device-Id and X-Device-Timestamp headers.
#
# Device PSK is the ATECC608B slot 4 HMAC key (hex-decoded from psk_hex).
# The firmware verifies using ATECC hardware HMAC or software fallback.
#
# Requires .psk_key file with slot 4 key hex.
# Works in --flash mode.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST032"
EGRESS="gw/st032/out"

PSK_KEY_FILE="$(_cred psk_key)"
if [ ! -f "$PSK_KEY_FILE" ]; then
    log_warn "ST032 requires .psk_key (ATECC slot 4 key hex)."
    printf "${_YLW}SKIP${_RST} %s — missing .psk_key file\n" "$TEST_ID"
    exit 0
fi

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST032_http_auth_hmac.json"

log_info "Waiting for device IP in serial log..."
if ! wait_serial "ip:" 30 2>/dev/null; then
    log_warn "Device IP not found in serial log"
fi
DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

wait_for_device_port "$DEVICE_IP" 8082 \
    || systest_fail "$TEST_ID" "Device http_listen port 8082 not reachable"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

# Compute HMAC-signed request: sig = HMAC-SHA256(psk, timestamp + uri)
TIMESTAMP=$(date +%s)
SIG=$(python3 "${SCRIPT_DIR}/hmac_tool.py" "${TIMESTAMP}/data")

log_info "POSTing with HMAC-signed auth (ts=${TIMESTAMP})..."
http_code=$(curl -s -o /dev/null -w '%{http_code}' \
    -X POST "http://${DEVICE_IP}:8082/data" \
    -H "Content-Type: application/json" \
    -H "X-Device-Id: sensor_hmac" \
    -H "X-Device-Timestamp: ${TIMESTAMP}" \
    -H "X-Device-Signature: ${SIG}" \
    -d '{"value":32}' \
    --max-time 15) \
    || systest_fail "$TEST_ID" "curl failed"

[ "$http_code" = "200" ] \
    || systest_fail "$TEST_ID" "Expected HTTP 200, got $http_code"

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No MQTT egress message after HMAC-signed POST"

echo "$payload" | grep -q "32" \
    || systest_fail "$TEST_ID" "Expected value 32 in egress payload: $payload"

systest_pass "$TEST_ID"
