#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST038 — mqtt_sub → sign_payload → mqtt_pub (ECDSA-signed egress)
#
# Publishes {"value":38} on the ingress topic.  The firmware signs the
# payload with ATECC608B slot 0 (ECDSA P-256) and publishes payload +
# 64-byte signature to the egress topic.
#
# Verification: ecdsa_verify.py splits payload from signature and
# verifies using the slot 0 public key from .ecdsa_pubkey.
#
# Requires .ecdsa_pubkey file with slot 0 public key hex.
# Works in --flash mode (needs ATECC608B hardware).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST038"
INGRESS="gw/st038/in"
EGRESS="gw/st038/out"

ECDSA_PUBKEY_FILE="$(_cred ecdsa_pubkey)"
if [ ! -f "$ECDSA_PUBKEY_FILE" ]; then
    log_warn "ST038 requires .ecdsa_pubkey (ATECC slot 0 public key hex)."
    printf "${_YLW}SKIP${_RST} %s — missing .ecdsa_pubkey file\n" "$TEST_ID"
    exit 0
fi

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST038_mqtt_pub_signed.json"

# Subscribe and capture raw binary output to a file
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")

mqtt_publish "$INGRESS" '{"value":38}'

# Wait for the message (binary: payload + 64-byte signature)
mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "No message received on $EGRESS within ${MQTT_RESULT_TIMEOUT}s"

# Verify ECDSA signature and extract payload
log_info "Verifying ECDSA signature..."
extracted=$(python3 "${SCRIPT_DIR}/ecdsa_verify.py" "$recv_file") \
    || systest_fail "$TEST_ID" "ECDSA signature verification failed"

echo "$extracted" | grep -q "38" \
    || systest_fail "$TEST_ID" "Expected value 38 in signed payload, got: $extracted"

log_info "ECDSA signature verified, payload correct."
systest_pass "$TEST_ID"
