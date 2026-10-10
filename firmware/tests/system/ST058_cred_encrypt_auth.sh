#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST058 — Credential encryption for password + auth_header fields
#
# Pipeline config contains:
#   ingress  mqtt_sub with username="gwuser", password="$encrypt:gwpass123"
#   egress   https_post with auth_header="$encrypt:Bearer test_token_58"
#
# Assertions:
#   1. Firmware boots and pipeline becomes ready.
#   2. Serial log contains "$enc:v" tokens (confirms plaintext was NOT stored).
#   3. Device connects to password-protected Mosquitto using decrypted password.
#   4. An MQTT message is forwarded to the HTTP POST receiver with correct
#      Authorization header (proves auth_header was decrypted).
#
# Extends ST049 (which tested psk + auth_header) to cover the password field.
#
# Requires device→host HTTP reachability (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST058"
INGRESS="gw/st058/in"
HTTP_RECV_PORT=8093
MQTT_USER="gwuser"
MQTT_PASS="gwpass123"

teardown() { systest_teardown; }
trap teardown EXIT

# Start HTTP POST receiver before firmware so it is ready for the first egress.
body_file=$(start_http_post_receiver "$HTTP_RECV_PORT")
headers_file="${body_file}.headers"
log_info "HTTP POST receiver ready, body file: $body_file"

# Start auth-protected broker (actual plaintext password).
start_mqtt_broker_with_auth "$MQTT_USER" "$MQTT_PASS"

ensure_idf
nvs_bin=$(gen_nvs_image "${SYSTEST_CONFIGS}/ST058_cred_encrypt_auth.json")
start_firmware "$nvs_bin"
wait_firmware_ready

# ── Assertion 2: NVS must store $enc:vN: tokens, not plaintext ────────────────
log_info "Checking serial log for encrypted NVS token format..."
wait_serial '\$enc:v[12]:' "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Serial log did not show \$enc:vN: token — plaintext credential may be stored"
log_info "Encrypted NVS token format confirmed in serial log."

# ── Assertion 3 + 4: Publish with auth → verify egress ───────────────────────
log_info "Publishing authenticated MQTT message..."
mosquitto_pub -h "$MQTT_HOST" -p "$MQTT_PORT" \
    -u "$MQTT_USER" -P "$MQTT_PASS" \
    -t "$INGRESS" -m '{"value":58}' \
    || systest_fail "$TEST_ID" "mosquitto_pub with auth failed"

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
    systest_fail "$TEST_ID" "No data received by HTTP POST receiver (port $HTTP_RECV_PORT) within ${MQTT_RESULT_TIMEOUT}s — device may have failed to connect with decrypted password"
fi

received=$(cat "$body_file")
log_info "HTTP received body: $received"

echo "$received" | grep -q "58" \
    || systest_fail "$TEST_ID" "Expected value 58 in HTTP egress body: $received"

# Verify Authorization header was decrypted correctly
log_info "Verifying Authorization header (decrypted auth_header)..."
if [ ! -s "$headers_file" ]; then
    systest_fail "$TEST_ID" "No headers file recorded by HTTP POST receiver"
fi

grep -q "Authorization: Bearer test_token_58" "$headers_file" \
    || systest_fail "$TEST_ID" "Expected 'Authorization: Bearer test_token_58' in egress headers — decryption may have failed"

log_info "Authorization header verified: decrypted credential matched."
systest_pass "$TEST_ID"
