#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST080 — VPN OTA reload: push config with wireguard section via config OTA
#
# Boots with no wireguard section (VPN disabled), then pushes a config OTA
# update that includes a wireguard section. Verifies:
#   1. Initial boot has no VPN (serial: "No 'wireguard' section")
#   2. Config OTA succeeds (config/ack status:ok)
#   3. VPN reload is triggered (serial: "VPN config reload")
#   4. Pipeline hot-reloads and continues to work
#
# Requires .config_hmac_key (hex-encoded ATECC slot 1 key) in tests/system/.
# Requires serial console access (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST080"
INGRESS="gw/st080/in"
EGRESS="gw/st080/out"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Guard: require HMAC key for authenticated config OTA
if [ ! -f "$(_cred config_hmac_key)" ]; then
    printf "${_YLW:-}SKIP${_RST:-} %s — missing .config_hmac_key (ATECC slot 1 hex key)\n" "$TEST_ID"
    exit 0
fi

teardown() { systest_teardown; }
trap teardown EXIT

systest_setup "ST080_vpn_ota_reload.json"

# Wait for OTA config MQTT client to connect and subscribe.
log_info "Waiting for OTA config MQTT connection..."
wait_serial "OTA MQTT connected, subscribing to config/update" "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "OTA config MQTT client did not connect"

# ---------------------------------------------------------------------------
# Step 1: Confirm no VPN initially
# ---------------------------------------------------------------------------
log_info "Step 1: Confirming no VPN on initial boot..."
wait_serial "No 'wireguard' section.*VPN disabled" "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "VPN 'no section' log not seen on boot"
log_info "Initial boot: no VPN."

# ---------------------------------------------------------------------------
# Step 2: Verify initial pipeline
# ---------------------------------------------------------------------------
log_info "Step 2: Verifying initial pipeline..."
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
wait_serial "\[SYSTEST\] ingress subscribed" "$MQTT_RESULT_TIMEOUT"
mqtt_publish "$INGRESS" '{"value":80}'

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message on initial pipeline"
echo "$payload" | grep -q "80" \
    || systest_fail "$TEST_ID" "Expected value 80, got: $payload"
log_info "Initial pipeline works."

# Record ingress-subscribed count before OTA
BEFORE_COUNT=$(grep -c "\[SYSTEST\] ingress subscribed" "$SERIAL_LOG" 2>/dev/null || echo 0)

# ---------------------------------------------------------------------------
# Step 3: Push config OTA with wireguard section
# ---------------------------------------------------------------------------
BROKER_URL="mqtt://${MQTT_HOST}:${MQTT_PORT}"
OTA_CONFIG_JSON=$(cat <<ENDJSON
{
  "ota_broker": "${BROKER_URL}",
  "wireguard": {
    "private_key": "\$encrypt:dGVzdHByaXZhdGVrZXliYXNlNjRzdHJpbmdwYWQ=",
    "address": "10.99.0.2",
    "peer": {
      "public_key": "dGVzdHB1YmxpY2tleWJhc2U2NHN0cmluZ3BhZA==",
      "endpoint": "192.0.2.1:51820",
      "allowed_ips": "10.99.0.0/24"
    },
    "reconnect_interval_sec": 5,
    "connect_timeout_sec": 5
  },
  "devices": [],
  "pipelines": [{
    "id": "st080",
    "exec": "dedicated",
    "ingress": {"type": "mqtt_sub", "config": {
      "broker": "${BROKER_URL}",
      "topic": "gw/st080/in",
      "qos": 0
    }},
    "stages": [],
    "egress": [{"type": "mqtt_pub", "config": {
      "broker": "${BROKER_URL}",
      "topic": "gw/st080/out",
      "qos": 0
    }}]
  }]
}
ENDJSON
)

# Compute HMAC
OTA_CONFIG_JSON_UNFORMATTED=$(python3 -c "import json,sys; print(json.dumps(json.loads(sys.stdin.read()), separators=(',',':')))" <<< "$OTA_CONFIG_JSON")
HMAC=$(PSK_KEY_FILE="$(_cred config_hmac_key)" python3 "${SCRIPT_DIR}/hmac_tool.py" "$OTA_CONFIG_JSON_UNFORMATTED")

OTA_PAYLOAD="{\"version\":1,\"json\":${OTA_CONFIG_JSON},\"hmac\":\"${HMAC}\"}"

log_info "Subscribing to config/ack..."
ack_file=$(mqtt_subscribe_bg "config/ack" "$MQTT_RESULT_TIMEOUT")

log_info "Publishing config OTA with wireguard section..."
mqtt_publish "config/update" "$OTA_PAYLOAD"

# ---------------------------------------------------------------------------
# Step 4: Wait for ACK
# ---------------------------------------------------------------------------
log_info "Waiting for config/ack..."
ack_payload=$(mqtt_wait_result "$ack_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No ACK received on config/ack"

echo "$ack_payload" | grep -q '"status":"ok"' \
    || systest_fail "$TEST_ID" "Config ACK status not ok — got: $ack_payload"
log_info "Config OTA ACK: $ack_payload"

# ---------------------------------------------------------------------------
# Step 5: Verify VPN reload was triggered
# ---------------------------------------------------------------------------
log_info "Step 5: Checking serial for VPN config reload..."
wait_serial "VPN config reload" "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "VPN config reload log not seen after OTA"
log_info "VPN reload triggered."

# ---------------------------------------------------------------------------
# Step 6: Wait for pipeline re-subscription and verify it works
# ---------------------------------------------------------------------------
log_info "Step 6: Waiting for pipeline re-subscription..."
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
    systest_fail "$TEST_ID" "Pipeline did not re-subscribe after OTA"
fi

recv_file2=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
sleep 2
mqtt_publish "$INGRESS" '{"value":180}'

payload2=$(mqtt_wait_result "$recv_file2" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No message after OTA reload"
echo "$payload2" | grep -q "180" \
    || systest_fail "$TEST_ID" "Expected value 180, got: $payload2"
log_info "Pipeline operational after VPN OTA reload."

systest_pass "$TEST_ID"
