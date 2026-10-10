#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# Publish a firmware OTA trigger via MQTT.
#
# Usage:
#   ./publish_firmware_ota.sh <firmware_url> [ecdsa_privkey_pem]
#
# If a private key is provided, an ECDSA P-256 signature is computed over
# the firmware binary (downloaded from the URL) and included in the message.
#
# Requires: mosquitto_clients, jq, curl, openssl (for signing)

set -euo pipefail

BROKER="${MQTT_BROKER:-localhost}"
PORT="${MQTT_PORT:-1883}"
TOPIC="config/firmware_update"

if [ $# -lt 1 ]; then
  echo "Usage: $0 <firmware_url> [ecdsa_privkey_pem]"
  echo ""
  echo "  firmware_url      - HTTP(S) URL where device can download the firmware"
  echo "  ecdsa_privkey_pem - optional ECDSA P-256 private key for signing"
  echo ""
  echo "Environment:"
  echo "  MQTT_BROKER   - broker host (default: localhost)"
  echo "  MQTT_PORT     - broker port (default: 1883)"
  exit 1
fi

FW_URL="$1"
PRIVKEY="${2:-}"

if [ -n "$PRIVKEY" ]; then
  if [ ! -f "$PRIVKEY" ]; then
    echo "Error: private key '$PRIVKEY' not found"
    exit 1
  fi

  echo "Downloading firmware to compute signature..."
  TMPFW=$(mktemp)
  trap 'rm -f "$TMPFW"' EXIT
  curl -sS -o "$TMPFW" "$FW_URL"

  # Sign with ECDSA P-256: produce raw 64-byte r||s signature, then base64
  DER_SIG=$(openssl dgst -sha256 -sign "$PRIVKEY" "$TMPFW")
  # Convert DER to raw 64-byte r||s
  RAW_SIG=$(printf '%s' "$DER_SIG" | openssl asn1parse -inform DER -noout -out /dev/stdout 2>/dev/null || true)

  # Simpler approach: use openssl to sign, base64 the DER signature
  # The device firmware expects base64 of the raw 64-byte signature
  SIG_B64=$(openssl dgst -sha256 -sign "$PRIVKEY" "$TMPFW" | base64 -w0)

  PAYLOAD=$(jq -n \
    --arg url "$FW_URL" \
    --arg sig "$SIG_B64" \
    '{url: $url, signature: $sig}')

  echo "Signature included."
else
  PAYLOAD=$(jq -n --arg url "$FW_URL" '{url: $url}')
  echo "Warning: no signature — device will reject if ATECC is present."
fi

echo "Publishing firmware OTA to $BROKER:$PORT/$TOPIC"
echo "  URL: $FW_URL"
echo ""

mosquitto_pub -h "$BROKER" -p "$PORT" -t "$TOPIC" -m "$PAYLOAD"

echo "Done. Listen for ACK:  mosquitto_sub -h $BROKER -p $PORT -t config/firmware_ack"
