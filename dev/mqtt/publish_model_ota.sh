#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# Publish a model OTA update via MQTT (chunked transfer).
#
# Usage:
#   ./publish_model_ota.sh <model_file> <version> <hmac_key_hex> [chunk_size]
#
# Requires: mosquitto_clients, openssl, base64, jq

set -euo pipefail

BROKER="${MQTT_BROKER:-localhost}"
PORT="${MQTT_PORT:-1883}"
TOPIC="model/chunk"
ACK_TOPIC="model/ack"

if [ $# -lt 3 ]; then
  echo "Usage: $0 <model_file> <version> <hmac_key_hex> [chunk_size]"
  echo ""
  echo "  model_file    - path to model binary (.tflite, .bin, etc.)"
  echo "  version       - monotonic version number (uint32)"
  echo "  hmac_key_hex  - HMAC key in hex (ATECC slot 1)"
  echo "  chunk_size    - bytes per chunk (default: 4096)"
  echo ""
  echo "Environment:"
  echo "  MQTT_BROKER   - broker host (default: localhost)"
  echo "  MQTT_PORT     - broker port (default: 1883)"
  exit 1
fi

MODEL_FILE="$1"
VERSION="$2"
HMAC_KEY_HEX="$3"
CHUNK_SIZE="${4:-4096}"

if [ ! -f "$MODEL_FILE" ]; then
  echo "Error: model file '$MODEL_FILE' not found"
  exit 1
fi

TOTAL_SIZE=$(stat -c%s "$MODEL_FILE")
TOTAL_CHUNKS=$(( (TOTAL_SIZE + CHUNK_SIZE - 1) / CHUNK_SIZE ))
SESSION_ID=$(head -c 16 /dev/urandom | xxd -p)

# Compute SHA-256 of the full file
SHA256=$(sha256sum "$MODEL_FILE" | awk '{print $1}')

# Compute HMAC-SHA256 over the raw 32-byte SHA-256 digest
HMAC=$(printf '%s' "$SHA256" | xxd -r -p | openssl dgst -sha256 -mac HMAC -macopt "hexkey:$HMAC_KEY_HEX" -hex | awk '{print $NF}')

echo "Publishing model OTA to $BROKER:$PORT/$TOPIC"
echo "  File:         $MODEL_FILE ($TOTAL_SIZE bytes)"
echo "  Chunks:       $TOTAL_CHUNKS x ${CHUNK_SIZE}B"
echo "  Session:      $SESSION_ID"
echo "  Version:      $VERSION"
echo "  SHA-256:      $SHA256"
echo "  HMAC:         $HMAC"
echo ""

LAST_CHUNK=$((TOTAL_CHUNKS - 1))

for i in $(seq 0 "$LAST_CHUNK"); do
  OFFSET=$((i * CHUNK_SIZE))
  DATA_B64=$(dd if="$MODEL_FILE" bs=1 skip="$OFFSET" count="$CHUNK_SIZE" 2>/dev/null | base64 -w0)

  if [ "$i" -eq 0 ] && [ "$i" -eq "$LAST_CHUNK" ]; then
    # Single chunk: include version, sha256, and hmac
    PAYLOAD=$(jq -n \
      --arg sid "$SESSION_ID" \
      --argjson ci "$i" \
      --argjson tc "$TOTAL_CHUNKS" \
      --argjson ts "$TOTAL_SIZE" \
      --argjson ver "$VERSION" \
      --arg data "$DATA_B64" \
      --arg sha "$SHA256" \
      --arg hmac "$HMAC" \
      '{session_id:$sid, chunk_index:$ci, total_chunks:$tc, total_size:$ts, version:$ver, data_b64:$data, sha256:$sha, hmac:$hmac}')
  elif [ "$i" -eq 0 ]; then
    # First chunk: include version
    PAYLOAD=$(jq -n \
      --arg sid "$SESSION_ID" \
      --argjson ci "$i" \
      --argjson tc "$TOTAL_CHUNKS" \
      --argjson ts "$TOTAL_SIZE" \
      --argjson ver "$VERSION" \
      --arg data "$DATA_B64" \
      '{session_id:$sid, chunk_index:$ci, total_chunks:$tc, total_size:$ts, version:$ver, data_b64:$data}')
  elif [ "$i" -eq "$LAST_CHUNK" ]; then
    # Last chunk: include sha256 and hmac
    PAYLOAD=$(jq -n \
      --arg sid "$SESSION_ID" \
      --argjson ci "$i" \
      --argjson tc "$TOTAL_CHUNKS" \
      --argjson ts "$TOTAL_SIZE" \
      --arg data "$DATA_B64" \
      --arg sha "$SHA256" \
      --arg hmac "$HMAC" \
      '{session_id:$sid, chunk_index:$ci, total_chunks:$tc, total_size:$ts, data_b64:$data, sha256:$sha, hmac:$hmac}')
  else
    # Middle chunk
    PAYLOAD=$(jq -n \
      --arg sid "$SESSION_ID" \
      --argjson ci "$i" \
      --argjson tc "$TOTAL_CHUNKS" \
      --argjson ts "$TOTAL_SIZE" \
      --arg data "$DATA_B64" \
      '{session_id:$sid, chunk_index:$ci, total_chunks:$tc, total_size:$ts, data_b64:$data}')
  fi

  echo "  Sending chunk $i/$LAST_CHUNK..."
  mosquitto_pub -h "$BROKER" -p "$PORT" -t "$TOPIC" -m "$PAYLOAD"
done

echo ""
echo "Done. Listen for ACK:  mosquitto_sub -h $BROKER -p $PORT -t $ACK_TOPIC"
