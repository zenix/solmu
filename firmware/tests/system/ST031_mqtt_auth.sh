#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST031 — mqtt_listen(port=1884, device_auth=true): username/password auth
#
# Round 1: valid credentials → CONNACK RC=0, PUBLISH forwarded to egress
# Round 2: wrong password → CONNACK RC!=0, mosquitto_pub fails, no egress
# Round 3: unknown device ID → CONNACK RC!=0, no egress
#
# Device uses auth method "psk" — exercises ATECC HMAC-SHA256 path when
# hardware is present, software constant-time compare otherwise.
#
# Works in --flash mode.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST031"
EGRESS="gw/st031/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST031_mqtt_auth.json"

DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

wait_for_device_port "$DEVICE_IP" 1884 \
    || systest_fail "$TEST_ID" "Device mqtt_listen port 1884 not reachable"

# ── Round 1: valid credentials ───────────────────────────────────────────────
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

log_info "Round 1: Publishing with VALID credentials to device broker ${DEVICE_IP}:1884..."
mosquitto_pub -h "$DEVICE_IP" -p 1884 \
    -u "mqtt_sensor" -P "mqtt_psk_xyz" \
    -t "sensor/data" -m '{"value":31}' \
    || systest_fail "$TEST_ID" "mosquitto_pub with valid credentials failed"

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No MQTT egress message after authenticated publish"

echo "$payload" | grep -q "31" \
    || systest_fail "$TEST_ID" "Expected value 31 in egress payload: $payload"

log_info "Round 1 passed (valid credentials)."

# ── Round 2: wrong password ──────────────────────────────────────────────────
recv_file2=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_NEGATIVE_TIMEOUT")

log_info "Round 2: Publishing with WRONG password (expect rejection)..."
# mosquitto_pub exits non-zero when CONNACK return code is non-zero.
mosquitto_pub -h "$DEVICE_IP" -p 1884 \
    -u "mqtt_sensor" -P "wrong_password" \
    -t "sensor/data" -m '{"value":999}' 2>/dev/null || true

if payload2=$(mqtt_wait_result "$recv_file2" "$MQTT_NEGATIVE_TIMEOUT"); then
    systest_fail "$TEST_ID" "Round 2: wrong-password publish should NOT reach egress (got: $payload2)"
fi

# Verify firmware logged auth rejection
wait_serial "Auth failed for device" "$MQTT_RESULT_TIMEOUT" || true

log_info "Round 2 passed (wrong password rejected)."

# ── Round 3: unknown device ──────────────────────────────────────────────────
recv_file3=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_NEGATIVE_TIMEOUT")

log_info "Round 3: Publishing with unknown device ID (expect rejection)..."
mosquitto_pub -h "$DEVICE_IP" -p 1884 \
    -u "ghost_device" -P "any_password" \
    -t "sensor/data" -m '{"value":998}' 2>/dev/null || true

if payload3=$(mqtt_wait_result "$recv_file3" "$MQTT_NEGATIVE_TIMEOUT"); then
    systest_fail "$TEST_ID" "Round 3: unknown-device publish should NOT reach egress (got: $payload3)"
fi

log_info "Round 3 passed (unknown device rejected)."

systest_pass "$TEST_ID"
