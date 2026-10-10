#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST062 — Config OTA authentication rejection
#
# Requires .config_hmac_key (hex-encoded ATECC slot 1 key) in tests/system/.
#
# Reuses ST022 config: passthrough pipeline + ota_broker.
#
# Tests:
#   1. Config update without HMAC field → NACK "hmac_required"
#   2. Config update with wrong HMAC → NACK "hmac_failed"
#   3. Config update with valid HMAC but version <= stored → NACK "version_rejected"
#   4. Verify pipeline unchanged (passthrough still works)
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST062"
INGRESS="gw/st022/in"
EGRESS="gw/st022/out"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Guard: require HMAC key
if [ ! -f "$(_cred config_hmac_key)" ]; then
    printf "${_YLW:-}SKIP${_RST:-} %s — missing .config_hmac_key (ATECC slot 1 hex key)\n" "$TEST_ID"
    exit 0
fi

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST022_ota_config.json"

# Wait for OTA config MQTT client to connect and subscribe.
log_info "Waiting for OTA config MQTT connection..."
wait_serial "OTA MQTT connected, subscribing to config/update" "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "OTA config MQTT client did not connect"

# Build a config JSON payload for the OTA envelope.
BROKER_URL="mqtt://${MQTT_HOST}:${MQTT_PORT}"
OTA_CONFIG_JSON=$(cat <<ENDJSON
{
  "ota_broker": "${BROKER_URL}",
  "devices": [],
  "pipelines": [{
    "id": "st062",
    "exec": "dedicated",
    "ingress": {"type": "mqtt_sub", "config": {
      "broker": "${BROKER_URL}",
      "topic": "gw/st062/in",
      "qos": 0
    }},
    "stages": [],
    "egress": [{"type": "mqtt_pub", "config": {
      "broker": "${BROKER_URL}",
      "topic": "gw/st062/out",
      "qos": 0
    }}]
  }]
}
ENDJSON
)

# ---------------------------------------------------------------------------
# Test 1: Config update without HMAC → "hmac_required"
# ---------------------------------------------------------------------------
log_info "Test 1: Config update without HMAC field..."

ack_file1=$(mqtt_subscribe_bg "config/ack" "$MQTT_RESULT_TIMEOUT")

OTA_PAYLOAD_NO_HMAC="{\"version\":1,\"json\":${OTA_CONFIG_JSON}}"
mqtt_publish "config/update" "$OTA_PAYLOAD_NO_HMAC"

ack1=$(mqtt_wait_result "$ack_file1" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No NACK received for config update without HMAC"
echo "$ack1" | grep -q '"hmac_required"' \
    || systest_fail "$TEST_ID" "Expected hmac_required NACK, got: $ack1"
log_info "Test 1 PASS: $ack1"

# ---------------------------------------------------------------------------
# Test 2: Config update with wrong HMAC → "hmac_failed"
# ---------------------------------------------------------------------------
log_info "Test 2: Config update with wrong HMAC..."

ack_file2=$(mqtt_subscribe_bg "config/ack" "$MQTT_RESULT_TIMEOUT")

WRONG_HMAC="0000000000000000000000000000000000000000000000000000000000000000"
OTA_PAYLOAD_BAD_HMAC="{\"version\":1,\"json\":${OTA_CONFIG_JSON},\"hmac\":\"${WRONG_HMAC}\"}"
mqtt_publish "config/update" "$OTA_PAYLOAD_BAD_HMAC"

ack2=$(mqtt_wait_result "$ack_file2" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No NACK received for config update with wrong HMAC"
echo "$ack2" | grep -q '"hmac_failed"' \
    || systest_fail "$TEST_ID" "Expected hmac_failed NACK, got: $ack2"
log_info "Test 2 PASS: $ack2"

# ---------------------------------------------------------------------------
# Test 3: Config update with valid HMAC but version <= stored → "version_rejected"
# ---------------------------------------------------------------------------
log_info "Test 3: Config update with valid HMAC but version 0 (replay)..."

# Compute a valid HMAC for the config JSON
COMPACT_JSON=$(python3 -c "
import json, sys
obj = json.loads('''${OTA_CONFIG_JSON}''')
print(json.dumps(obj, separators=(',', ':')))
")

VALID_HMAC=$(python3 -c "
import hmac, hashlib
key = bytes.fromhex(open('$(_cred config_hmac_key)').read().strip())
msg = '''${COMPACT_JSON}'''.encode()
print(hmac.new(key, msg, hashlib.sha256).hexdigest())
")

ack_file3=$(mqtt_subscribe_bg "config/ack" "$MQTT_RESULT_TIMEOUT")

OTA_PAYLOAD_REPLAY="{\"version\":0,\"json\":${OTA_CONFIG_JSON},\"hmac\":\"${VALID_HMAC}\"}"
mqtt_publish "config/update" "$OTA_PAYLOAD_REPLAY"

ack3=$(mqtt_wait_result "$ack_file3" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No NACK received for config replay (version 0)"
echo "$ack3" | grep -q '"version_rejected"' \
    || systest_fail "$TEST_ID" "Expected version_rejected NACK, got: $ack3"
log_info "Test 3 PASS: $ack3"

# ---------------------------------------------------------------------------
# Test 4: Verify pipeline unchanged (passthrough still works)
# ---------------------------------------------------------------------------
log_info "Test 4: Verifying pipeline unchanged after rejections..."

recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
sleep 2
mqtt_publish "$INGRESS" '{"value":99}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message on egress — pipeline should be unchanged after rejected OTA"
echo "$payload" | grep -q '"value"' \
    || systest_fail "$TEST_ID" "Expected 'value' in passthrough output, got: $payload"
log_info "Test 4 PASS: Pipeline unchanged, passthrough works: $payload"

systest_pass "$TEST_ID"
