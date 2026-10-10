#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST022 — Config OTA hot-reload: passthrough → unit_convert via MQTT config/update
#
# Requires .config_hmac_key (hex-encoded ATECC slot 1 key) in tests/system/.
#
# Pipeline (initial):
#   mqtt_sub(gw/st022/in) → (no stages) → mqtt_pub(gw/st022/out)
#
# Pipeline (after OTA):
#   mqtt_sub(gw/st022/in) → unit_convert(celsius→fahrenheit) → mqtt_pub(gw/st022/out)
#
# Flow:
#   1. Boot with passthrough + ota_broker
#   2. Verify initial passthrough (value 42 passes unchanged)
#   3. Publish new config to config/update with unit_convert stage + HMAC
#   4. Wait for config/ack with status:ok
#   5. Wait for pipeline to reload and re-subscribe
#   6. Verify unit conversion (celsius:0 → fahrenheit:32)
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST022"
INGRESS="gw/st022/in"
EGRESS="gw/st022/out"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Guard: require HMAC key for authenticated config OTA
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

# ---------------------------------------------------------------------------
# Step 1: Verify initial passthrough pipeline
# ---------------------------------------------------------------------------
log_info "Verifying initial passthrough pipeline..."
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"value":42}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message received on egress (initial passthrough)"
echo "$payload" | grep -q '"value"' \
    || systest_fail "$TEST_ID" "Expected 'value' field in initial passthrough, got: $payload"
log_info "Initial passthrough verified: $payload"

# Record ingress-subscribed count before OTA (for count-based re-subscription detection)
BEFORE_COUNT=$(grep -c "\[SYSTEST\] ingress subscribed" "$SERIAL_LOG" 2>/dev/null || echo 0)

# ---------------------------------------------------------------------------
# Step 2: Publish OTA config update
# ---------------------------------------------------------------------------
# Build OTA payload at runtime with correct broker URLs for current mode.
BROKER_URL="mqtt://${MQTT_HOST}:${MQTT_PORT}"
OTA_CONFIG_JSON=$(cat <<ENDJSON
{
  "ota_broker": "${BROKER_URL}",
  "devices": [],
  "pipelines": [{
    "id": "st022",
    "exec": "dedicated",
    "ingress": {"type": "mqtt_sub", "config": {
      "broker": "${BROKER_URL}",
      "topic": "gw/st022/in",
      "qos": 0
    }},
    "stages": [{"type": "transform", "name": "unit_convert",
      "config": {"field": "celsius", "m": 1.8, "b": 32, "label": "fahrenheit"}}],
    "egress": [{"type": "mqtt_pub", "config": {
      "broker": "${BROKER_URL}",
      "topic": "gw/st022/out",
      "qos": 0
    }}]
  }]
}
ENDJSON
)

# Compute HMAC over unformatted JSON (matches cJSON_PrintUnformatted on device)
OTA_CONFIG_JSON_UNFORMATTED=$(python3 -c "import json,sys; print(json.dumps(json.loads(sys.stdin.read()), separators=(',',':')))" <<< "$OTA_CONFIG_JSON")
HMAC=$(PSK_KEY_FILE="$(_cred config_hmac_key)" python3 "${SCRIPT_DIR}/hmac_tool.py" "$OTA_CONFIG_JSON_UNFORMATTED")

# Wrap in OTA envelope with HMAC
OTA_PAYLOAD="{\"version\":1,\"json\":${OTA_CONFIG_JSON},\"hmac\":\"${HMAC}\"}"

log_info "Subscribing to config/ack..."
ack_file=$(mqtt_subscribe_bg "config/ack" "$MQTT_RESULT_TIMEOUT")

log_info "Publishing config OTA update to config/update..."
mqtt_publish "config/update" "$OTA_PAYLOAD"

# ---------------------------------------------------------------------------
# Step 3: Wait for ACK
# ---------------------------------------------------------------------------
log_info "Waiting for config/ack..."
ack_payload=$(mqtt_wait_result "$ack_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No ACK received on config/ack"

echo "$ack_payload" | grep -q '"status":"ok"' \
    || systest_fail "$TEST_ID" "Config ACK status not ok — got: $ack_payload"
log_info "Config OTA ACK: $ack_payload"

# ---------------------------------------------------------------------------
# Step 4: Wait for serial confirmation + pipeline re-subscription
# ---------------------------------------------------------------------------
wait_serial "Config update v1 applied successfully" "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Serial log did not confirm config update applied"

# Count-based wait: poll until [SYSTEST] ingress subscribed count increases
log_info "Waiting for reloaded pipeline to re-subscribe..."
elapsed=0
while [ "$elapsed" -lt "$MQTT_RESULT_TIMEOUT" ]; do
    AFTER_COUNT=$(grep -c "\[SYSTEST\] ingress subscribed" "$SERIAL_LOG" 2>/dev/null || echo 0)
    if [ "$AFTER_COUNT" -gt "$BEFORE_COUNT" ]; then
        log_info "Pipeline re-subscribed (count: $BEFORE_COUNT → $AFTER_COUNT)"
        break
    fi
    sleep 1
    elapsed=$((elapsed + 1))
done
if [ "$AFTER_COUNT" -le "$BEFORE_COUNT" ]; then
    systest_fail "$TEST_ID" "Pipeline did not re-subscribe after OTA config update"
fi

# ---------------------------------------------------------------------------
# Step 5: Verify unit_convert stage is active
# ---------------------------------------------------------------------------
log_info "Verifying unit_convert after OTA reload..."
recv_file2=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
sleep 2
mqtt_publish "$INGRESS" '{"celsius":0}'

payload2=$(mqtt_wait_result "$recv_file2" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message received after config OTA reload"
echo "$payload2" | grep -q '"fahrenheit"' \
    || systest_fail "$TEST_ID" "Field 'fahrenheit' not found after OTA reload: $payload2"
echo "$payload2" | grep -qE '"fahrenheit"\s*:\s*32' \
    || systest_fail "$TEST_ID" "Expected fahrenheit=32 after OTA reload: $payload2"

systest_pass "$TEST_ID"
