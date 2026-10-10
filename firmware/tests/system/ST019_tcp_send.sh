#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST019 — mqtt_sub → tcp_send(host=10.0.0.1, port=9001)
# Publishes a message on the MQTT ingress; the device forwards it over TCP to a
# socat listener on the host. The received data must contain the original payload.
#
# Requires device→host TCP reachability (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST019"
INGRESS="gw/st019/in"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST019_tcp_send.json"

tcp_recv_file=$(start_tcp_listener "$TCP_LISTENER_PORT")
log_info "TCP listener ready, recv file: $tcp_recv_file"

mqtt_publish "$INGRESS" '{"value":33}'

# Wait up to 10 s for data to appear in the TCP receive file
log_info "Waiting for TCP data..."
elapsed=0
while [ "$elapsed" -lt 10 ]; do
    if [ -s "$tcp_recv_file" ]; then
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done

if [ ! -s "$tcp_recv_file" ]; then
    systest_fail "$TEST_ID" "No data received on TCP listener (port $TCP_LISTENER_PORT) within 10s"
fi

received=$(cat "$tcp_recv_file")
log_info "TCP received: $received"

echo "$received" | grep -q "33" \
    || systest_fail "$TEST_ID" "Expected value 33 in TCP egress data: $received"

systest_pass "$TEST_ID"
