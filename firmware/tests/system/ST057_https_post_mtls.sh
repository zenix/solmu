#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST057 — https_post with mTLS (mutual TLS)
#
# mqtt_sub (ingress) → https_post (egress) with ca_cert_pem,
# client_cert_pem, and client_key_pem.
# Publishes {"value":57} on the MQTT ingress; the device forwards it via
# https_post over an mTLS connection to an HTTPS POST receiver.
# Verifies that the full mTLS handshake completes and the payload arrives.
#
# Distinct from ST043 which tests the aws_iot module — this tests the
# generic https_post module with mTLS.
#
# Requires device→host HTTPS reachability (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST057"
INGRESS="gw/st057/in"
HTTPS_RECV_PORT=8446

teardown() { systest_teardown; }
trap teardown EXIT

gen_mock_certs
certs_dir="${SYSTEST_TMP}/certs"

# Start HTTPS POST receiver with mTLS (requires client cert)
body_file=$(start_http_post_receiver "$HTTPS_RECV_PORT" \
    --certfile "${certs_dir}/mock_server.crt" \
    --keyfile "${certs_dir}/mock_server.key" \
    --cafile "${certs_dir}/mock_ca.crt")
headers_file="${body_file}.headers"
log_info "HTTPS POST receiver (mTLS) ready, body file: $body_file"

systest_setup "ST057_https_post_mtls.json"

mqtt_publish "$INGRESS" '{"value":57}'

# Wait up to 15 s for data to appear in the HTTPS receiver body file
log_info "Waiting for HTTPS POST data (mTLS)..."
elapsed=0
while [ "$elapsed" -lt 15 ]; do
    if [ -s "$body_file" ]; then
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done

if [ ! -s "$body_file" ]; then
    systest_fail "$TEST_ID" "No data received by HTTPS POST receiver (mTLS, port $HTTPS_RECV_PORT) within 15s"
fi

received=$(cat "$body_file")
log_info "HTTPS received body (mTLS): $received"

echo "$received" | grep -q "57" \
    || systest_fail "$TEST_ID" "Expected value 57 in HTTPS mTLS egress body: $received"

log_info "mTLS handshake succeeded, payload delivered."
systest_pass "$TEST_ID"
