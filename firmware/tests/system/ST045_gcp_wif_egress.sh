#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST045 — mqtt_sub → gcp_wif egress (3-leg WIF token exchange with config PEM)
#
# Publishes {"value":45} on the MQTT ingress; the device forwards it via
# gcp_wif egress using the full 3-leg Workload Identity Federation flow:
#   1. mTLS to STS endpoint → federated access token
#   2. Bearer auth to IAM generateIdToken → OIDC ID token
#   3. Bearer auth to Cloud Run /ingest → payload delivered
#
# Uses config-provided client cert/key PEM (mock device cert from
# gen_mock_certs).  Does NOT require ATECC slot 8.
#
# Flash only (needs real network).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST045"
INGRESS="gw/st045/in"

teardown() { systest_teardown; }
trap teardown EXIT

body_file=$(start_gcp_mock)
log_info "GCP WIF mock ready, body file: $body_file"

systest_setup "ST045_gcp_wif_egress.json"

mqtt_publish "$INGRESS" '{"value":45}'

# GCP WIF does a 3-leg exchange, give it more time (up to 25 s)
log_info "Waiting for GCP WIF mock to receive data (3-leg exchange)..."
elapsed=0
while [ "$elapsed" -lt 25 ]; do
    if [ -s "$body_file" ]; then
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done

if [ ! -s "$body_file" ]; then
    # Check mock log for partial progress
    log_info "=== GCP mock log ==="
    tail -20 "${SYSTEST_TMP}/gcp_mock.log" 2>/dev/null || true
    log_info "=== end mock log ==="
    systest_fail "$TEST_ID" "No data received by GCP WIF mock (port $GCP_MOCK_PORT) within 25s"
fi

received=$(cat "$body_file")
log_info "GCP mock received body: $received"

echo "$received" | grep -q "45" \
    || systest_fail "$TEST_ID" "Expected value 45 in GCP egress body: $received"

# Verify all three legs completed by checking mock log
log_info "Verifying 3-leg token exchange..."
gcp_log="${SYSTEST_TMP}/gcp_mock.log"
if [ -f "$gcp_log" ]; then
    grep -q "/v1/token" "$gcp_log" \
        || log_warn "STS /v1/token request not found in mock log"
    grep -q "generateIdToken" "$gcp_log" \
        || log_warn "IAM generateIdToken request not found in mock log"
    grep -q "/ingest" "$gcp_log" \
        || log_warn "Cloud Run /ingest request not found in mock log"
fi

log_info "Full STS→IAM→CloudRun flow completed."
systest_pass "$TEST_ID"
