#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST039 — mqtt_sub → sign_payload → http_send (ECDSA-signed HTTP egress)
#
# Publishes {"value":39} on the MQTT ingress.  The firmware signs the
# payload with ATECC608B slot 0 (ECDSA P-256) and sends payload +
# 64-byte signature via http_send to a Python receiver on the host.
#
# Requires .ecdsa_pubkey file with slot 0 public key hex.
# Flash only (needs ATECC608B + host reachability).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST039"
INGRESS="gw/st039/in"
HTTP_RECV_PORT=8090

ECDSA_PUBKEY_FILE="$(_cred ecdsa_pubkey)"
if [ ! -f "$ECDSA_PUBKEY_FILE" ]; then
    log_warn "ST039 requires .ecdsa_pubkey (ATECC slot 0 public key hex)."
    printf "${_YLW}SKIP${_RST} %s — missing .ecdsa_pubkey file\n" "$TEST_ID"
    exit 0
fi

teardown() { systest_teardown; }
trap teardown EXIT

body_file=$(start_http_post_receiver "$HTTP_RECV_PORT")
log_info "HTTP POST receiver ready, body file: $body_file"

systest_setup "ST039_http_send_signed.json"

mqtt_publish "$INGRESS" '{"value":39}'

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

echo "$extracted" | grep -q "39" \
    || systest_fail "$TEST_ID" "Expected value 39 in signed payload, got: $extracted"

log_info "ECDSA signature verified, payload correct."
systest_pass "$TEST_ID"
