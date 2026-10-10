#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST064 — ble_scan (RuuviTag DF5) → range_check → mqtt_pub
#
# Verifies that BLE scanning picks up a nearby RuuviTag, decodes its
# Data Format 5 advertisement, and publishes the JSON payload via MQTT.
#
# Requires:
#   RUUVI_MAC  — MAC address of a powered-on RuuviTag (e.g. AA:BB:CC:DD:EE:FF)
#   --flash mode (real ESP32-C6 with BLE radio)
#   CONFIG_GATEWAY_INGRESS_BLE=y in firmware build
#
# Skips gracefully if RUUVI_MAC is not set.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST064"
EGRESS="gw/st064/out"

# ---------------------------------------------------------------------------
# Guard: skip if no RuuviTag MAC provided
# ---------------------------------------------------------------------------
RUUVI_MAC="E7:6C:B6:73:97:D1"
if [ -z "${RUUVI_MAC:-}" ]; then
    printf "${_YLW}SKIP${_RST} %s — RUUVI_MAC not set (export RUUVI_MAC=AA:BB:CC:DD:EE:FF)\n" "$TEST_ID"
    exit 0
fi

RUUVI_DEVICE_ID="ruuvi_test"

teardown() { systest_teardown; }
trap teardown EXIT

# ---------------------------------------------------------------------------
# Prepare config with actual MAC + host IP substituted
# ---------------------------------------------------------------------------

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TEMP_CONFIG=$(mktemp /tmp/ST064_XXXXXX.json)

sed -e "s/__RUUVI_MAC__/${RUUVI_MAC}/g" \
    -e "s/__RUUVI_DEVICE_ID__/${RUUVI_DEVICE_ID}/g" \
    -e "s/__HOST_IP__/${HOST_IP}/g" \
    "${SYSTEST_CONFIGS}/ST064_ble_scan_ruuvi.json" > "$TEMP_CONFIG"

# ---------------------------------------------------------------------------
# Boot device
# ---------------------------------------------------------------------------

start_mqtt_broker
nvs_bin=$(gen_nvs_image "$TEMP_CONFIG")
start_firmware "$nvs_bin"
rm -f "$TEMP_CONFIG"

# Wait for pipeline + BLE scan ready
wait_serial "\[SYSTEST\] pipeline ready" 60 \
    || systest_fail "$TEST_ID" "Pipeline did not become ready"

wait_serial "\[SYSTEST\] ble_scan started" 30 \
    || systest_fail "$TEST_ID" "BLE scan did not start (is CONFIG_GATEWAY_INGRESS_BLE=y?)"

# ---------------------------------------------------------------------------
# Subscribe and wait for RuuviTag data
# ---------------------------------------------------------------------------

BLE_TIMEOUT="${BLE_TIMEOUT:-30}"

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$BLE_TIMEOUT")

log_info "Waiting up to ${BLE_TIMEOUT}s for RuuviTag $RUUVI_MAC data..."
payload=$(mqtt_wait_result "$recv_file" "$BLE_TIMEOUT") \
    || systest_fail "$TEST_ID" "No BLE data received on $EGRESS within ${BLE_TIMEOUT}s"

log_info "Received: $payload"

# ---------------------------------------------------------------------------
# Validate JSON payload
# ---------------------------------------------------------------------------

echo "$payload" | grep -q '"type":"ruuvitag"' \
    || systest_fail "$TEST_ID" "Expected type=ruuvitag in payload: $payload"

echo "$payload" | grep -q '"format":5' \
    || systest_fail "$TEST_ID" "Expected format=5 in payload: $payload"

echo "$payload" | grep -q '"temperature"' \
    || systest_fail "$TEST_ID" "Expected temperature field in payload: $payload"

echo "$payload" | grep -q '"rssi"' \
    || systest_fail "$TEST_ID" "Expected rssi field in payload: $payload"

systest_pass "$TEST_ID"
