#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST034 — mqtt_listen(port=1884, device_auth=true): MQTT 5.0 Enhanced Auth
#
# Production-like auth: PSK never travels on the wire.
# Uses MQTT 5.0 Enhanced Authentication (IOTGW-HMAC-SHA256):
#   1. Client CONNECT with auth_method + device_id
#   2. Server sends 32-byte challenge
#   3. Client responds with HMAC-SHA256(psk, challenge)
#   4. Server verifies via ATECC608B or software fallback
#
# Round 1: valid credentials → CONNACK Success, PUBLISH forwarded
# Round 2: wrong key → auth rejection, no egress
# Round 3: unknown device → auth rejection, no egress
#
# Requires .psk_key file with slot 4 key hex.
# Works in --flash mode.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST034"
EGRESS="gw/st034/out"

PSK_KEY_FILE="$(_cred psk_key)"
if [ ! -f "$PSK_KEY_FILE" ]; then
    log_warn "ST034 requires .psk_key (ATECC slot 4 key hex)."
    printf "${_YLW}SKIP${_RST} %s — missing .psk_key file\n" "$TEST_ID"
    exit 0
fi

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST034_mqtt_auth_enhanced.json"

DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

wait_for_device_port "$DEVICE_IP" 1884 \
    || systest_fail "$TEST_ID" "Device mqtt_listen port 1884 not reachable"

# ── Round 1: valid credentials via Enhanced Auth ────────────────────────────
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

log_info "Round 1: Publishing with VALID key via MQTT 5.0 Enhanced Auth..."
python3 "${SCRIPT_DIR}/mqtt5_auth_client.py" \
    --host "$DEVICE_IP" --port 1884 \
    --device-id "mqtt_hmac" \
    --key-file "$PSK_KEY_FILE" \
    --topic "sensor/data" \
    --payload '{"value":34}' \
    || systest_fail "$TEST_ID" "Enhanced Auth publish failed"

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No MQTT egress message after Enhanced Auth publish"

echo "$payload" | grep -q "34" \
    || systest_fail "$TEST_ID" "Expected value 34 in egress payload: $payload"

log_info "Round 1 passed (valid Enhanced Auth)."

# ── Round 2: wrong key (expect rejection) ───────────────────────────────────
recv_file2=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_NEGATIVE_TIMEOUT")

log_info "Round 2: Publishing with WRONG key (expect rejection)..."
echo "0000000000000000000000000000000000000000000000000000000000000000" \
    > "${SYSTEST_TMP}/bad_key.tmp"
python3 "${SCRIPT_DIR}/mqtt5_auth_client.py" \
    --host "$DEVICE_IP" --port 1884 \
    --device-id "mqtt_hmac" \
    --key-file "${SYSTEST_TMP}/bad_key.tmp" \
    --topic "sensor/data" \
    --payload '{"value":999}' 2>/dev/null || true

if payload2=$(mqtt_wait_result "$recv_file2" "$MQTT_NEGATIVE_TIMEOUT"); then
    systest_fail "$TEST_ID" "Round 2: wrong-key publish should NOT reach egress (got: $payload2)"
fi

wait_serial "Enhanced auth failed" "$MQTT_RESULT_TIMEOUT" || true

log_info "Round 2 passed (wrong key rejected)."

# ── Round 3: unknown device (expect rejection) ─────────────────────────────
recv_file3=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_NEGATIVE_TIMEOUT")

log_info "Round 3: Publishing with unknown device ID (expect rejection)..."
python3 "${SCRIPT_DIR}/mqtt5_auth_client.py" \
    --host "$DEVICE_IP" --port 1884 \
    --device-id "ghost_device" \
    --key-file "$PSK_KEY_FILE" \
    --topic "sensor/data" \
    --payload '{"value":998}' 2>/dev/null || true

if payload3=$(mqtt_wait_result "$recv_file3" "$MQTT_NEGATIVE_TIMEOUT"); then
    systest_fail "$TEST_ID" "Round 3: unknown-device publish should NOT reach egress (got: $payload3)"
fi

log_info "Round 3 passed (unknown device rejected)."

systest_pass "$TEST_ID"
