#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# Monitor all OTA-related MQTT topics (subscriptions + ACKs).
#
# Usage: ./monitor.sh
#
# Requires: mosquitto_clients

set -euo pipefail

BROKER="${MQTT_BROKER:-localhost}"
PORT="${MQTT_PORT:-1883}"

echo "Monitoring OTA topics on $BROKER:$PORT"
echo "  config/update          (config OTA)"
echo "  config/ack             (config ACK)"
echo "  model/chunk            (model OTA)"
echo "  model/ack              (model ACK)"
echo "  config/firmware_update (firmware OTA)"
echo "  config/firmware_ack    (firmware ACK)"
echo ""
echo "Press Ctrl+C to stop."
echo "---"

mosquitto_sub -h "$BROKER" -p "$PORT" -v \
  -t "config/update" \
  -t "config/ack" \
  -t "model/chunk" \
  -t "model/ack" \
  -t "config/firmware_update" \
  -t "config/firmware_ack"
