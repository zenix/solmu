#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST041 — mqtt_sub → sign_payload → tcp_send (ECDSA-signed TCP egress)
#
# Publishes {"value":41} on the MQTT ingress.  The firmware signs the
# payload with ATECC608B slot 0 (ECDSA P-256) and sends payload +
# 64-byte signature via tcp_send to a socat listener on the host.
#
# Basic tcp_send is already tested in ST019; this test adds ECDSA signing.
#
# Requires .ecdsa_pubkey file with slot 0 public key hex.
# Flash only (needs ATECC608B + host reachability).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST041"
INGRESS="gw/st041/in"

ECDSA_PUBKEY_FILE="$(_cred ecdsa_pubkey)"
if [ ! -f "$ECDSA_PUBKEY_FILE" ]; then
    log_warn "ST041 requires .ecdsa_pubkey (ATECC slot 0 public key hex)."
    printf "${_YLW}SKIP${_RST} %s — missing .ecdsa_pubkey file\n" "$TEST_ID"
    exit 0
fi

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST041_tcp_send_signed.json"

tcp_recv_file=$(start_tcp_listener "$TCP_LISTENER_PORT")
log_info "TCP listener ready, recv file: $tcp_recv_file"

mqtt_publish "$INGRESS" '{"value":41}'

# Wait up to 15 s for data to appear in the TCP receive file
log_info "Waiting for TCP data..."
elapsed=0
while [ "$elapsed" -lt 15 ]; do
    if [ -s "$tcp_recv_file" ]; then
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done

if [ ! -s "$tcp_recv_file" ]; then
    systest_fail "$TEST_ID" "No data received on TCP listener (port $TCP_LISTENER_PORT) within 15s"
fi

# Verify ECDSA signature and extract payload
log_info "Verifying ECDSA signature..."
extracted=$(python3 "${SCRIPT_DIR}/ecdsa_verify.py" "$tcp_recv_file") \
    || systest_fail "$TEST_ID" "ECDSA signature verification failed"

echo "$extracted" | grep -q "41" \
    || systest_fail "$TEST_ID" "Expected value 41 in signed payload, got: $extracted"

log_info "ECDSA signature verified, payload correct."
systest_pass "$TEST_ID"
