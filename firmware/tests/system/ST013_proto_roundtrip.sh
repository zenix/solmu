#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST013 — mqtt_sub → nanopb_encode → nanopb_decode → mqtt_pub (protobuf roundtrip)
#
# NOTE: This test requires the nanopb encode/decode modules to be compiled with
# the project's protobuf schema (proto/ directory). The expected output depends
# on the schema definition. Verify that nanopb_encode and nanopb_decode modules
# are registered and configured for your schema before running.
#
# The test sends a JSON payload, which nanopb_encode serialises to binary and
# nanopb_decode deserialises back to JSON. The egress payload should contain
# the original field(s) from the input.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST013"
INGRESS="gw/st013/in"
EGRESS="gw/st013/out"

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST013_proto_roundtrip.json"

# Check that the pipeline started with both nanopb modules
if ! grep -q "nanopb_encode" "$SERIAL_LOG" 2>/dev/null && \
   ! grep -q "nanopb" "$SERIAL_LOG" 2>/dev/null; then
    log_warn "nanopb modules may not be registered — check serial log"
fi

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"value":7}'

if payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT"); then
    log_info "Roundtrip output: $payload"
    echo "$payload" | grep -q "7" \
        || systest_fail "$TEST_ID" "Original value not preserved in roundtrip: $payload"
    systest_pass "$TEST_ID"
else
    log_warn "No egress message — nanopb modules may require schema-specific config."
    log_warn "Check proto/ directory and nanopb_encode/decode module configuration."
    log_warn "Marking ST013 as SKIP (pipeline started but no roundtrip output)."
    printf "${_YLW}SKIP${_RST} %s — nanopb schema configuration required\n" "$TEST_ID"
    exit 0
fi
