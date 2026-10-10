#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST047 — mqtt_sub → aws_iot egress error path (HTTP 403 → DLQ)
#
# The AWS IoT mock is started with --reject-all (returns 403 for every
# request).  Publishes a message and verifies the DLQ count increments,
# confirming error handling works for cloud egress failures.
#
# Flash only (needs real network + ATECC608B for device ID).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST047"
INGRESS="gw/st047/in"

teardown() { systest_teardown; }
trap teardown EXIT

body_file=$(start_aws_mock "false" "--reject-all")
log_info "AWS IoT mock (reject-all) ready, body file: $body_file"

systest_setup "ST047_aws_iot_reject.json"

mqtt_publish "$INGRESS" '{"value":47}'

# Wait for the DLQ count to reach 1 (message rejected by mock → egress error)
log_info "Waiting for DLQ count to increment (egress rejection)..."
assert_dlq_count 1 "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Expected DLQ count=1 after AWS IoT 403 rejection"

# Body file should be empty (mock rejected the request before recording)
if [ -s "$body_file" ]; then
    log_warn "Body file unexpectedly has data (reject-all should not record)"
fi

log_info "AWS IoT egress error path verified (403 → DLQ)."
systest_pass "$TEST_ID"
