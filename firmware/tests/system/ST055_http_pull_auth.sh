#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST055 — http_pull with auth_header
#
# http_pull (ingress) with Authorization header → mqtt_pub (egress).
# The device polls a local Python HTTP server that requires a matching
# Authorization header.  The server returns {"value":55} only when the
# correct header is present (401 otherwise).  Verifies that the device
# sends the configured auth_header in GET requests.
#
# Requires device→host HTTP reachability (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST055"
EGRESS="gw/st055/out"

teardown() { systest_teardown; }
trap teardown EXIT

start_http_auth_server "$HTTP_SERVER_PORT" "Bearer pull_token_55" '{"value":55}'

start_mqtt_broker

ensure_idf
nvs_bin=$(gen_nvs_image "${SYSTEST_CONFIGS}/ST055_http_pull_auth.json")
start_firmware "$nvs_bin"
wait_firmware_ready

recv_file=$(mqtt_subscribe_bg "$EGRESS" 20)

# The device polls every 2 s; wait up to 20 s for the first message.
payload=$(mqtt_wait_result "$recv_file" 20) \
    || systest_fail "$TEST_ID" "No MQTT egress message from http_pull within 20s"

echo "$payload" | grep -q "55" \
    || systest_fail "$TEST_ID" "Expected value 55 from http_pull with auth: $payload"

systest_pass "$TEST_ID"
