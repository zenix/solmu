#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST043 — mqtt_sub → aws_iot egress with mTLS (ATECC opaque signing)
#
# Publishes {"value":43} on the MQTT ingress; the device forwards it via
# aws_iot egress using mTLS — client certificate from ATECC608B slot 8
# and private key stays in ATECC slot 0 (opaque signing via
# atca_mbedtls_pk_init).  The mock server requires a client cert
# during the TLS handshake.
#
# Requires slot 8 provisioned with a cert matching slot 0's public key
# (run gen_slot8_cert.sh + flash_step.sh 7).
#
# Flash only (needs ATECC608B + real network).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST043"
INGRESS="gw/st043/in"

ATECC_PUBKEY_FILE="$(_cred atecc_slot0_pubkey)"
if [ ! -f "$ATECC_PUBKEY_FILE" ]; then
    log_warn "ST043 requires .atecc_slot0_pubkey (run gen_slot8_cert.sh + flash_step.sh 7)."
    printf "${_YLW}SKIP${_RST} %s — missing .atecc_slot0_pubkey file\n" "$TEST_ID"
    exit 0
fi

teardown() { systest_teardown; }
trap teardown EXIT

body_file=$(start_aws_mock "true")
log_info "AWS IoT mock (mTLS required) ready, body file: $body_file"

systest_setup "ST043_aws_iot_mtls.json"

mqtt_publish "$INGRESS" '{"value":43}'

# Wait up to 15 s for data to appear in the mock body file
log_info "Waiting for AWS IoT mock to receive data (mTLS)..."
elapsed=0
while [ "$elapsed" -lt 15 ]; do
    if [ -s "$body_file" ]; then
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done

if [ ! -s "$body_file" ]; then
    systest_fail "$TEST_ID" "No data received by AWS IoT mock (mTLS, port $AWS_MOCK_PORT) within 15s"
fi

received=$(cat "$body_file")
log_info "AWS mock received body (mTLS): $received"

echo "$received" | grep -q "43" \
    || systest_fail "$TEST_ID" "Expected value 43 in AWS mTLS egress body: $received"

log_info "mTLS handshake succeeded, payload delivered."
systest_pass "$TEST_ID"
