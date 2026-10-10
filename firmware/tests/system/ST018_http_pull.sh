#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST018 — http_pull(url=http://10.0.0.1:8080/data.json, interval_ms=2000) → mqtt_pub
# The device polls a local Python HTTP server every 2 s. The host serves a
# fixture JSON file and subscribes to the MQTT egress topic to verify receipt.
#
# Requires device→host HTTP reachability (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST018"
EGRESS="gw/st018/out"
HTTP_DIR="${SYSTEST_TMP}/st018_http"



teardown() { systest_teardown; }
trap teardown EXIT

# Create fixture file before starting the firmware so it's available immediately.
mkdir -p "$HTTP_DIR"
printf '{"value":88,"source":"http_pull"}\n' > "${HTTP_DIR}/data.json"

start_mqtt_broker
start_http_server "$HTTP_DIR" "$HTTP_SERVER_PORT"

local_nvs_bin=$(gen_nvs_image "${SYSTEST_CONFIGS}/ST018_http_pull.json")
start_firmware "$local_nvs_bin"
wait_firmware_ready

recv_file=$(mqtt_subscribe_bg "$EGRESS" 20)
# The device polls every 2 s; wait up to 20 s for the first message.
payload=$(mqtt_wait_result "$recv_file" 20) \
    || systest_fail "$TEST_ID" "No MQTT egress message from http_pull within 20s"

echo "$payload" | grep -q "88" \
    || systest_fail "$TEST_ID" "Expected value 88 from http_pull fixture: $payload"

systest_pass "$TEST_ID"
