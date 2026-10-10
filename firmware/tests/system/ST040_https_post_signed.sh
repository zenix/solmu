#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST040 — mqtt_sub → sign_payload → https_post (ECDSA-signed HTTPS egress)
#
# Publishes {"value":40} on the MQTT ingress.  The firmware signs the
# payload with ATECC608B slot 0 (ECDSA P-256) and sends payload +
# 64-byte signature via https_post to a Python receiver on the host.
# Also verifies the Authorization header is forwarded.
#
# Uses plain HTTP URL for testing (no TLS certs needed on receiver).
#
# Requires .ecdsa_pubkey file with slot 0 public key hex.
# Flash only (needs ATECC608B + host reachability).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST040"
INGRESS="gw/st040/in"
HTTP_RECV_PORT=8091

ECDSA_PUBKEY_FILE="$(_cred ecdsa_pubkey)"
if [ ! -f "$ECDSA_PUBKEY_FILE" ]; then
    log_warn "ST040 requires .ecdsa_pubkey (ATECC slot 0 public key hex)."
    printf "${_YLW}SKIP${_RST} %s — missing .ecdsa_pubkey file\n" "$TEST_ID"
    exit 0
fi

teardown() { systest_teardown; }
trap teardown EXIT

body_file=$(start_http_post_receiver "$HTTP_RECV_PORT")
headers_file="${body_file}.headers"
log_info "HTTP POST receiver ready, body file: $body_file"

systest_setup "ST040_https_post_signed.json"

mqtt_publish "$INGRESS" '{"value":40}'

# Wait up to 15 s for data to appear in the HTTP receiver body file
log_info "Waiting for HTTP POST data..."
elapsed=0
while [ "$elapsed" -lt 15 ]; do
    if [ -s "$body_file" ]; then
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done

if [ ! -s "$body_file" ]; then
    systest_fail "$TEST_ID" "No data received by HTTP POST receiver (port $HTTP_RECV_PORT) within 15s"
fi

# Verify ECDSA signature and extract payload
log_info "Verifying ECDSA signature..."
extracted=$(python3 "${SCRIPT_DIR}/ecdsa_verify.py" "$body_file") \
    || systest_fail "$TEST_ID" "ECDSA signature verification failed"

echo "$extracted" | grep -q "40" \
    || systest_fail "$TEST_ID" "Expected value 40 in signed payload, got: $extracted"

log_info "ECDSA signature verified, payload correct."

# Verify Authorization header was sent
log_info "Verifying Authorization header..."
if [ ! -s "$headers_file" ]; then
    systest_fail "$TEST_ID" "No headers file recorded by HTTP POST receiver"
fi

grep -q "Authorization: Bearer test_token_st040" "$headers_file" \
    || systest_fail "$TEST_ID" "Expected 'Authorization: Bearer test_token_st040' in headers"

log_info "Authorization header verified."
systest_pass "$TEST_ID"
