#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# Publish a config OTA update via MQTT.
#
# Usage:
#   ./publish_config_ota.sh <config.json> <version> <hmac_key_hex>
#
# The config JSON is compacted (no whitespace) before HMAC computation,
# matching the device's cJSON_PrintUnformatted behaviour.
#
# Requires: mosquitto_clients, jq, openssl

set -euo pipefail

BROKER="${MQTT_BROKER:-localhost}"
PORT="${MQTT_PORT:-1883}"
TOPIC="config/update"

if [ $# -lt 3 ]; then
  echo "Usage: $0 <config.json> <version> <hmac_key_hex>"
  echo ""
  echo "  config.json   - path to JSON config file"
  echo "  version       - monotonic version number (uint32, must be > device's current)"
  echo "  hmac_key_hex  - HMAC key in hex (ATECC slot 1)"
  echo ""
  echo "Environment:"
  echo "  MQTT_BROKER   - broker host (default: localhost)"
  echo "  MQTT_PORT     - broker port (default: 1883)"
  exit 1
fi

CONFIG_FILE="$1"
VERSION="$2"
HMAC_KEY_HEX="$3"

if [ ! -f "$CONFIG_FILE" ]; then
  echo "Error: config file '$CONFIG_FILE' not found"
  exit 1
fi

# Compact JSON (no whitespace) — must match device-side cJSON_PrintUnformatted
COMPACT_JSON=$(jq -c '.' "$CONFIG_FILE")

# Compute HMAC-SHA256 over the compact JSON
HMAC=$(printf '%s' "$COMPACT_JSON" | openssl dgst -sha256 -mac HMAC -macopt "hexkey:$HMAC_KEY_HEX" -hex | awk '{print $NF}')

# Build the OTA payload
PAYLOAD=$(jq -n \
  --argjson json "$COMPACT_JSON" \
  --argjson version "$VERSION" \
  --arg hmac "$HMAC" \
  '{json: $json, version: $version, hmac: $hmac}')

echo "Publishing config OTA to $BROKER:$PORT/$TOPIC"
echo "  Version: $VERSION"
echo "  HMAC:    $HMAC"
echo ""

mosquitto_pub -h "$BROKER" -p "$PORT" -t "$TOPIC" -m "$PAYLOAD"

echo "Done. Listen for ACK:  mosquitto_sub -h $BROKER -p $PORT -t config/ack"
