#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST046 — mqtt_sub → gcp_wif egress with ATECC slot 8 cert (3-leg WIF)
#
# Same as ST045 but client_cert_pem is empty in config, which triggers
# use_atecc_cert=true — the device reads the X.509 cert from ATECC608B
# slot 8 via tls_helper_get_device_cert_pem().  The private key stays in
# ATECC slot 0 (opaque signing via atca_mbedtls_pk_init).
#
# Requires slot 8 provisioned with a cert matching slot 0's public key
# (run gen_slot8_cert.sh + flash_step.sh 7).
#
# Flash only (needs ATECC608B + real network).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST046"
INGRESS="gw/st046/in"

ATECC_PUBKEY_FILE="$(_cred atecc_slot0_pubkey)"
if [ ! -f "$ATECC_PUBKEY_FILE" ]; then
    log_warn "ST046 requires .atecc_slot0_pubkey (run gen_slot8_cert.sh + flash_step.sh 7)."
    printf "${_YLW}SKIP${_RST} %s — missing .atecc_slot0_pubkey file\n" "$TEST_ID"
    exit 0
fi

teardown() { systest_teardown; }
trap teardown EXIT

body_file=$(start_gcp_mock)
log_info "GCP WIF mock (ATECC cert) ready, body file: $body_file"

systest_setup "ST046_gcp_wif_atecc.json"

mqtt_publish "$INGRESS" '{"value":46}'

# GCP WIF does a 3-leg exchange, give it more time (up to 25 s)
log_info "Waiting for GCP WIF mock to receive data (ATECC cert, 3-leg)..."
elapsed=0
while [ "$elapsed" -lt 25 ]; do
    if [ -s "$body_file" ]; then
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done

if [ ! -s "$body_file" ]; then
    log_info "=== GCP mock log ==="
    tail -20 "${SYSTEST_TMP}/gcp_mock.log" 2>/dev/null || true
    log_info "=== end mock log ==="
    systest_fail "$TEST_ID" "No data received by GCP WIF mock (ATECC, port $GCP_MOCK_PORT) within 25s"
fi

received=$(cat "$body_file")
log_info "GCP mock received body (ATECC cert): $received"

echo "$received" | grep -q "46" \
    || systest_fail "$TEST_ID" "Expected value 46 in GCP ATECC egress body: $received"

log_info "ATECC slot 8 cert + 3-leg WIF flow completed."
systest_pass "$TEST_ID"
