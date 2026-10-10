#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST033 — tcp_listen(device_auth=true): HMAC-signed auth frame + data → egress
#
# Production-like auth: PSK never travels on the wire.
# Sends JSON auth frame {"id":"...","ts":"...","sig":"HMAC(psk,ts)"}
# instead of cleartext {"id":"...","token":"..."}.
#
# Device PSK is the ATECC608B slot 4 HMAC key (hex-decoded from psk_hex).
# The firmware verifies using ATECC hardware HMAC or software fallback.
#
# Requires .psk_key file with slot 4 key hex.
# Works in --flash mode.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST033"
EGRESS="gw/st033/out"

PSK_KEY_FILE="$(_cred psk_key)"
if [ ! -f "$PSK_KEY_FILE" ]; then
    log_warn "ST033 requires .psk_key (ATECC slot 4 key hex)."
    printf "${_YLW}SKIP${_RST} %s — missing .psk_key file\n" "$TEST_ID"
    exit 0
fi

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST033_tcp_auth_hmac.json"

DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

wait_for_device_port "$DEVICE_IP" 9001 \
    || systest_fail "$TEST_ID" "Device tcp_listen port 9001 not reachable"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

# Compute HMAC-signed auth frame: sig = HMAC-SHA256(psk, ts)
TIMESTAMP=$(date +%s)
SIG=$(python3 "${SCRIPT_DIR}/hmac_tool.py" "${TIMESTAMP}")

log_info "Connecting to TCP ${DEVICE_IP}:9001, sending HMAC-signed auth frame..."
{
    printf '{"id":"tcp_hmac","ts":"%s","sig":"%s"}' "$TIMESTAMP" "$SIG"
    sleep 1
    printf '{"value":33}'
    sleep 1
} | timeout 20 nc -q 2 "$DEVICE_IP" 9001 \
    || log_warn "nc exited non-zero (may be normal after remote close)"

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No MQTT egress message after HMAC-signed TCP session"

echo "$payload" | grep -q "33" \
    || systest_fail "$TEST_ID" "Expected value 33 in egress payload: $payload"

systest_pass "$TEST_ID"
