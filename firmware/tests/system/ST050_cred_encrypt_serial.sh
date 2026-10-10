#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST050 — Serial crypto commands: status, encrypt, and salt uniqueness.
#
# Exercises the device-side "crypto" console commands:
#   crypto status  → must report "available: yes"
#   crypto encrypt → must return a "$enc:vN:..." token
#   crypto encrypt (again) → token must differ from the first (salt uniqueness)
#
# Then pushes an OTA config update that uses the captured token as a PSK,
# publishes a matching MQTT message, and verifies it reaches egress.
# This proves the firmware can both encrypt (via serial) and decrypt (at
# runtime in a pipeline) the same credential.
#
# Requires serial console access (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST050"
INGRESS="gw/st050/in"
EGRESS="gw/st050/out"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Guard: require HMAC key for authenticated config OTA
if [ ! -f "$(_cred config_hmac_key)" ]; then
    printf "${_YLW:-}SKIP${_RST:-} %s — missing .config_hmac_key (ATECC slot 1 hex key)\n" "$TEST_ID"
    exit 0
fi

teardown() { systest_teardown; }
trap teardown EXIT

# Boot with a passthrough pipeline that includes ota_broker so OTA config
# push (step 4) works.  The device needs to subscribe to config/update.
systest_setup "ST050_cred_encrypt_serial.json"

# Wait for OTA config MQTT client to connect.
log_info "Waiting for OTA config MQTT connection..."
wait_serial "OTA MQTT connected, subscribing to config/update" "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "OTA config MQTT client did not connect"

# ---------------------------------------------------------------------------
# Helper: send a console command and wait for a response pattern.
# ---------------------------------------------------------------------------
_serial_cmd() {
    local cmd="$1"
    local response_pattern="$2"
    local timeout="${3:-${MQTT_RESULT_TIMEOUT:-30}}"

    log_info "Serial cmd: '$cmd'"

    printf '%s\r\n' "$cmd" > "$DEVICE_PORT" 2>/dev/null || true

    wait_serial "$response_pattern" "$timeout" \
        || { log_error "No response to '$cmd' (pattern: $response_pattern)"; return 1; }
}

# ---------------------------------------------------------------------------
# Helper: send a serial command and extract a $enc:vN: token from NEW lines
# only.  Avoids the stale-match problem where wait_serial finds tokens from
# earlier commands.
#
# Usage: token=$(_serial_encrypt_and_capture "crypto encrypt <b64>")
# ---------------------------------------------------------------------------
_serial_encrypt_and_capture() {
    local cmd="$1"
    local timeout="${2:-${MQTT_RESULT_TIMEOUT:-30}}"
    local before_lines
    before_lines=$(wc -l < "$SERIAL_LOG" 2>/dev/null || echo 0)

    log_info "Serial cmd: '$cmd'"

    printf '%s\r\n' "$cmd" > "$DEVICE_PORT" 2>/dev/null || true

    # Poll NEW serial log lines for a $enc:vN: token.
    local elapsed=0
    local token=""
    while [ "$elapsed" -lt "$timeout" ]; do
        token=$(tail -n +"$((before_lines + 1))" "$SERIAL_LOG" 2>/dev/null \
            | grep -oE '\$enc:v[12]:[A-Za-z0-9+/=]+' \
            | head -1 || true)
        if [ -n "$token" ]; then
            echo "$token"
            return 0
        fi
        sleep 1
        elapsed=$((elapsed + 1))
    done

    log_error "No \$enc:vN: token in new serial output after '$cmd'"
    return 1
}

# ---------------------------------------------------------------------------
# Step 1: Verify crypto subsystem is available
# ---------------------------------------------------------------------------
log_info "Step 1: Checking crypto status via serial console..."
_serial_cmd "crypto status" "available: yes" \
    || systest_fail "$TEST_ID" "'crypto status' did not report 'available: yes'"
log_info "Crypto subsystem reports available."

# ---------------------------------------------------------------------------
# Step 2: Encrypt a test secret and capture the $enc:vN: token
# ---------------------------------------------------------------------------
SECRET_PLAINTEXT="test_secret"
SECRET_B64=$(printf '%s' "$SECRET_PLAINTEXT" | base64 | tr -d '\n')
log_info "Step 2: Encrypting '$SECRET_PLAINTEXT' (base64: $SECRET_B64)..."

TOKEN1=$(_serial_encrypt_and_capture "crypto encrypt ${SECRET_B64}") \
    || systest_fail "$TEST_ID" "'crypto encrypt' did not return a \$enc:vN: token"

log_info "First token: $TOKEN1"

# ---------------------------------------------------------------------------
# Step 3: Encrypt the same secret again — token must differ (salt uniqueness)
# ---------------------------------------------------------------------------
log_info "Step 3: Encrypting same secret again to check salt uniqueness..."

TOKEN2=$(_serial_encrypt_and_capture "crypto encrypt ${SECRET_B64}") \
    || systest_fail "$TEST_ID" "Second 'crypto encrypt' did not return a \$enc:vN: token"

log_info "Second token: $TOKEN2"

if [ "$TOKEN1" = "$TOKEN2" ]; then
    systest_fail "$TEST_ID" "Both encrypt calls produced the same token — salt uniqueness failed"
fi
log_info "Salt uniqueness confirmed: tokens differ."

# ---------------------------------------------------------------------------
# Step 4: Push OTA config using the captured $enc:vN: token as PSK
#         then verify an MQTT message authenticates successfully.
# ---------------------------------------------------------------------------
log_info "Step 4: Pushing OTA config with captured encrypted token as PSK..."

BROKER_URL="mqtt://${MQTT_HOST}:${MQTT_PORT}"

OTA_CONFIG_JSON=$(cat <<ENDJSON
{
  "ota_broker": "${BROKER_URL}",
  "devices": [],
  "pipelines": [{
    "id": "st050",
    "exec": "dedicated",
    "ingress": {
      "type": "mqtt_sub",
      "config": {
        "broker": "${BROKER_URL}",
        "topic": "${INGRESS}",
        "qos": 0,
        "auth": [{
          "device_id": "*",
          "method": "psk",
          "psk": "${TOKEN1}"
        }]
      }
    },
    "stages": [],
    "egress": [{
      "type": "mqtt_pub",
      "config": {
        "broker": "${BROKER_URL}",
        "topic": "${EGRESS}",
        "qos": 0
      }
    }]
  }]
}
ENDJSON
)

# Compute HMAC over unformatted JSON (matches cJSON_PrintUnformatted on device)
OTA_CONFIG_JSON_UNFORMATTED=$(python3 -c "import json,sys; print(json.dumps(json.loads(sys.stdin.read()), separators=(',',':')))" <<< "$OTA_CONFIG_JSON")
HMAC=$(PSK_KEY_FILE="$(_cred config_hmac_key)" python3 "${SCRIPT_DIR}/hmac_tool.py" "$OTA_CONFIG_JSON_UNFORMATTED")

# Record ingress-subscribed count BEFORE OTA push (for count-based re-subscription detection)
BEFORE_COUNT=$(grep -c "\[SYSTEST\] ingress subscribed" "$SERIAL_LOG" 2>/dev/null || echo 0)

OTA_PAYLOAD="{\"version\":1,\"json\":${OTA_CONFIG_JSON},\"hmac\":\"${HMAC}\"}"

ack_file=$(mqtt_subscribe_bg "config/ack" "$MQTT_RESULT_TIMEOUT")
log_info "Publishing OTA config update..."
mqtt_publish "config/update" "$OTA_PAYLOAD"

ack_payload=$(mqtt_wait_result "$ack_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No ACK received on config/ack after OTA push"

echo "$ack_payload" | grep -q '"status":"ok"' \
    || systest_fail "$TEST_ID" "OTA config ACK not ok — got: $ack_payload"
log_info "OTA config ACK: $ack_payload"

wait_serial "Config update v1 applied successfully" "$MQTT_RESULT_TIMEOUT" \
    || systest_fail "$TEST_ID" "Serial log did not confirm config update applied"

# Count-based wait: poll until [SYSTEST] ingress subscribed count increases
log_info "Waiting for reloaded pipeline to subscribe to $INGRESS..."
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
# Step 5: Publish with HMAC-signed PSK auth and verify egress delivery
# ---------------------------------------------------------------------------
log_info "Step 5: Publishing authenticated message using decrypted PSK..."
recv_file=$(mqtt_subscribe_bg "$EGRESS" "$MQTT_RESULT_TIMEOUT")
sleep 2

# Compute HMAC-SHA256(psk="test_secret", timestamp) for the firmware's auth check.
TIMESTAMP=$(date +%s)
HMAC_SIG=$(python3 -c "
import hmac, hashlib
key = '${SECRET_PLAINTEXT}'.encode()
msg = '${TIMESTAMP}'.encode()
print(hmac.new(key, msg, hashlib.sha256).hexdigest())
")

mqtt_publish "$INGRESS" "{\"value\":50,\"ts\":${TIMESTAMP},\"sig\":\"${HMAC_SIG}\"}" \
    || systest_fail "$TEST_ID" "mqtt_publish failed"

payload=$(mqtt_wait_result "$recv_file" "$MQTT_RESULT_TIMEOUT") \
    || systest_fail "$TEST_ID" "No MQTT egress message — encrypted PSK may not have decrypted correctly"

echo "$payload" | grep -q "50" \
    || systest_fail "$TEST_ID" "Expected value 50 in egress payload: $payload"

log_info "Message authenticated and forwarded — serial crypto encrypt verified end-to-end."

systest_pass "$TEST_ID"
