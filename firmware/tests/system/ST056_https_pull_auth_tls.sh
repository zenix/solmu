#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST056 — https_pull with auth_header + CA cert
#
# https_pull (ingress) with Authorization header and ca_cert_pem → mqtt_pub.
# The device polls an HTTPS server (TLS with mock certs) that requires a
# matching Authorization header.  Verifies both TLS server cert validation
# (using ca_cert_pem) and auth_header inclusion in GET requests.
#
# Requires device→host HTTPS reachability (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST056"
EGRESS="gw/st056/out"
HTTPS_PORT=8446

teardown() { systest_teardown; }
trap teardown EXIT

gen_mock_certs
certs_dir="${SYSTEST_TMP}/certs"

# Start HTTPS auth server (TLS, no client cert required)
start_http_auth_server "$HTTPS_PORT" "Bearer pull_token_56" '{"value":56}' \
    --certfile "${certs_dir}/mock_server.crt" \
    --keyfile "${certs_dir}/mock_server.key"

start_mqtt_broker

ensure_idf
nvs_bin=$(gen_nvs_image "${SYSTEST_CONFIGS}/ST056_https_pull_auth_tls.json")
start_firmware "$nvs_bin"
wait_firmware_ready

recv_file=$(mqtt_subscribe_bg "$EGRESS" 20)

# The device polls every 2 s; wait up to 20 s for the first message.
payload=$(mqtt_wait_result "$recv_file" 20) \
    || systest_fail "$TEST_ID" "No MQTT egress message from https_pull within 20s"

echo "$payload" | grep -q "56" \
    || systest_fail "$TEST_ID" "Expected value 56 from https_pull with auth+TLS: $payload"

systest_pass "$TEST_ID"
