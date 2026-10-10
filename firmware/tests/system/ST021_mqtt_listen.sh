#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST021 — mqtt_listen(port=1883) → mqtt_pub
#
# The device runs an embedded receive-only MQTT broker.  The host connects as
# an MQTT client and publishes messages; the gateway forwards each PUBLISH
# through the pipeline to the MQTT egress topic.
#
# Two protocol versions are exercised in sequence:
#   Round 1 — MQTT 3.1.1 (mosquitto_pub default): value 55
#   Round 2 — MQTT 5.0   (mosquitto_pub -V mqttv5): value 99
#
# Requires host→device network reachability (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST021"
EGRESS="gw/st021/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST021_mqtt_listen.json"

# Resolve device IP from serial log (provisioning logs "ip:<addr>").
DEVICE_IP="${DEVICE_IP:-$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null \
    | tail -1 | cut -d: -f2 || echo "192.168.1.100")}"
log_info "Device IP: $DEVICE_IP"

# Wait for the device's mqtt_listen socket to be accepting connections before
# attempting the MQTT connection.  Ensures mqtt_accept_task has completed its
# socket/bind/listen setup after being created by pipeline_router_start(), and
# that the egress mqtt_pub has connected before incoming SYNs are processed.
wait_for_device_port "$DEVICE_IP" 1883 \
    || systest_fail "$TEST_ID" "Device mqtt_listen port 1883 not reachable — check SLIP bridge and firmware boot"

# ── Round 1: MQTT 3.1.1 client ──────────────────────────────────────────────

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

log_info "Publishing to device broker ${DEVICE_IP}:1883 (MQTT 3.1.1)..."
mosquitto_pub -h "$DEVICE_IP" -p 1883 -t "sensor/data" -m '{"value":55}' \
    || systest_fail "$TEST_ID" "mosquitto_pub (MQTT 3.1.1) to device broker failed"

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No egress message after MQTT 3.1.1 publish to device broker"

echo "$payload" | grep -q "55" \
    || systest_fail "$TEST_ID" "Expected value 55 in egress payload: $payload"

log_info "MQTT 3.1.1 forwarding verified."

# ── Round 2: MQTT 5.0 client ────────────────────────────────────────────────
# The first mosquitto_pub has disconnected; mqtt_listen loops back to accept()
# before mqtt_subscribe_bg's 2-second registration delay expires.

recv_file2=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

log_info "Publishing to device broker ${DEVICE_IP}:1883 (MQTT 5.0)..."
mosquitto_pub -h "$DEVICE_IP" -p 1883 -t "sensor/data" -m '{"value":99}' -V mqttv5 \
    || systest_fail "$TEST_ID" "mosquitto_pub (MQTT 5.0) to device broker failed"

payload2=$(mqtt_wait_result "$recv_file2" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No egress message after MQTT 5.0 publish to device broker"

echo "$payload2" | grep -q "99" \
    || systest_fail "$TEST_ID" "Expected value 99 in egress payload: $payload2"

log_info "MQTT 5.0 forwarding verified."

systest_pass "$TEST_ID"
