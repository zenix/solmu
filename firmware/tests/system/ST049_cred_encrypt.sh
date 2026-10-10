#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST049 — Credential encryption: $encrypt: tokens are stored as $enc:v1: in NVS
#         and decrypted correctly at runtime.
#
# Pipeline config contains:
#   ingress  mqtt_sub with psk = "$encrypt:test_psk_secret_123"
#   egress   https_post with auth_header = "$encrypt:Bearer test_token_xyz"
#
# Assertions:
#   1. Firmware boots and pipeline becomes ready.
#   2. An MQTT message authenticated with HMAC-PSK "test_psk_secret_123"
#      is forwarded to the HTTP POST receiver (proves PSK was decrypted).
#   3. The Authorization header received by the HTTP receiver matches
#      "Bearer test_token_xyz" (proves auth_header token was decrypted).
#   4. Serial log contains "$enc:v1:" tokens (confirms plaintext was NOT stored).
#
# Requires device→host HTTP reachability (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST049"
INGRESS="test/encrypt/in"
HTTP_RECV_PORT=8888

teardown() { systest_teardown; }
trap teardown EXIT

# Start the HTTP POST receiver before firmware so it is ready when the device
# sends its first egress message.
body_file=$(start_http_post_receiver "$HTTP_RECV_PORT")
headers_file="${body_file}.headers"
log_info "HTTP POST receiver ready, body file: $body_file"

systest_setup "ST049_cred_encrypt.json"

# ── Assertion 4 (early): NVS must store $enc:vN: tokens, not plaintext ────────
log_info "Checking serial log for encrypted NVS token format..."
wait_serial '\$enc:v[12]:' "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Serial log did not show \$enc:vN: token — plaintext credential may be stored"
log_info "Encrypted NVS token format confirmed in serial log."

# ── Assertion 2: PSK decrypted → authenticated MQTT message forwarded ─────────
# Compute HMAC-SHA256(psk="test_psk_secret_123", message) for PSK auth.
# The firmware uses the PSK as a shared secret for HMAC-based ingress auth.
PSK="test_psk_secret_123"
TIMESTAMP=$(date +%s)
HMAC_SIG=$(python3 -c "
import hmac, hashlib, sys
key = '${PSK}'.encode()
msg = '${TIMESTAMP}'.encode()
print(hmac.new(key, msg, hashlib.sha256).hexdigest())
")

log_info "Publishing authenticated MQTT message (ts=${TIMESTAMP}, sig=${HMAC_SIG})..."
mosquitto_pub -h "$MQTT_HOST" -p "$MQTT_PORT" \
    -t "$INGRESS" \
    -m "{\"value\":49,\"ts\":${TIMESTAMP},\"sig\":\"${HMAC_SIG}\"}" \
    || systest_fail "$TEST_ID" "mosquitto_pub failed"

# ── Assertion 3: auth_header decrypted → Authorization header correct ─────────
log_info "Waiting for HTTP POST data (egress)..."
elapsed=0
while [ "$elapsed" -lt "$MQTT_RESULT_TIMEOUT" ]; do
    if [ -s "$body_file" ]; then
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done

if [ ! -s "$body_file" ]; then
    systest_fail "$TEST_ID" "No data received by HTTP POST receiver (port $HTTP_RECV_PORT) within ${MQTT_RESULT_TIMEOUT}s"
fi

received=$(cat "$body_file")
log_info "HTTP received body: $received"

echo "$received" | grep -q "49" \
    || systest_fail "$TEST_ID" "Expected value 49 in HTTP egress body: $received"

log_info "Verifying Authorization header (decrypted auth_header)..."
if [ ! -s "$headers_file" ]; then
    systest_fail "$TEST_ID" "No headers file recorded by HTTP POST receiver"
fi

grep -q "Authorization: Bearer test_token_xyz" "$headers_file" \
    || systest_fail "$TEST_ID" "Expected 'Authorization: Bearer test_token_xyz' in egress headers — decryption may have failed"

log_info "Authorization header verified: decrypted credential matched."

systest_pass "$TEST_ID"
