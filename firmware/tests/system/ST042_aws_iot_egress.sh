#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST042 — mqtt_sub → aws_iot egress (HTTPS POST to AWS IoT mock, no mTLS)
#
# Publishes {"value":42} on the MQTT ingress; the device forwards it via
# aws_iot egress (HTTPS POST) to a local mock server impersonating AWS IoT
# Core.  Verifies body arrives at /topics/<prefix>/out.
#
# No client certificate required — tests basic TLS + config parsing + URL
# building + payload delivery.
#
# Flash only (needs real network + ATECC608B for device ID).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST042"
INGRESS="gw/st042/in"

teardown() { systest_teardown; }
trap teardown EXIT

body_file=$(start_aws_mock "false")
log_info "AWS IoT mock ready, body file: $body_file"

systest_setup "ST042_aws_iot_egress.json"

mqtt_publish "$INGRESS" '{"value":42}'

# Wait up to 15 s for data to appear in the mock body file
log_info "Waiting for AWS IoT mock to receive data..."
elapsed=0
while [ "$elapsed" -lt 15 ]; do
    if [ -s "$body_file" ]; then
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done

if [ ! -s "$body_file" ]; then
    systest_fail "$TEST_ID" "No data received by AWS IoT mock (port $AWS_MOCK_PORT) within 15s"
fi

received=$(cat "$body_file")
log_info "AWS mock received body: $received"

echo "$received" | grep -q "42" \
    || systest_fail "$TEST_ID" "Expected value 42 in AWS egress body: $received"

systest_pass "$TEST_ID"
