#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST036 — mqtt_sub → http_send egress (new module)
#
# Publishes {"value":36} on the MQTT ingress; the device forwards it via
# http_send (HTTP POST) to a Python receiver on the host.  The received
# body must contain the original payload.
#
# Requires device→host HTTP reachability (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST036"
INGRESS="gw/st036/in"
HTTP_RECV_PORT=8090

teardown() { systest_teardown; }
trap teardown EXIT

body_file=$(start_http_post_receiver "$HTTP_RECV_PORT")
log_info "HTTP POST receiver ready, body file: $body_file"

systest_setup "ST036_http_send_egress.json"

mqtt_publish "$INGRESS" '{"value":36}'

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

echo "$received" | grep -q "36" \
    || systest_fail "$TEST_ID" "Expected value 36 in HTTP egress body: $received"

systest_pass "$TEST_ID"
