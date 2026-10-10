#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST054 — http_send with auth_header
#
# mqtt_sub (ingress) → http_send (egress) with Authorization header.
# Publishes {"value":54} on the MQTT ingress; the device forwards it via
# http_send (HTTP POST with Authorization header) to a Python receiver
# on the host.  Verifies both the body content and the Authorization header.
#
# Requires device→host HTTP reachability (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST054"
INGRESS="gw/st054/in"
HTTP_RECV_PORT=8092

teardown() { systest_teardown; }
trap teardown EXIT

body_file=$(start_http_post_receiver "$HTTP_RECV_PORT")
headers_file="${body_file}.headers"
log_info "HTTP POST receiver ready, body file: $body_file"

systest_setup "ST054_http_send_auth.json"

mqtt_publish "$INGRESS" '{"value":54}'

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

received=$(cat "$body_file")
log_info "HTTP received body: $received"

echo "$received" | grep -q "54" \
    || systest_fail "$TEST_ID" "Expected value 54 in HTTP egress body: $received"

# Verify Authorization header was sent
log_info "Verifying Authorization header..."
if [ ! -s "$headers_file" ]; then
    systest_fail "$TEST_ID" "No headers file recorded by HTTP POST receiver"
fi

grep -q "Authorization: Bearer http_send_token_54" "$headers_file" \
    || systest_fail "$TEST_ID" "Expected 'Authorization: Bearer http_send_token_54' in headers"

log_info "Authorization header verified."
systest_pass "$TEST_ID"
