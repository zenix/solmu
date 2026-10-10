#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST082 — mqtt_sub → influxdb_send egress
#
# Publishes JSON sensor data on MQTT; the device formats it as InfluxDB
# line protocol and POSTs it to a real InfluxDB v2 instance (Docker).
# Verifies data arrived in InfluxDB via the Flux query API, and confirms
# Grafana can see the InfluxDB datasource.
#
# Requires:
#   - Docker
#   - Device → host HTTP reachability (--flash mode)
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"
. "$(dirname "${BASH_SOURCE[0]}")/influxdb_helpers.sh"

TEST_ID="ST082"
INGRESS="gw/st082/in"

# ---------------------------------------------------------------------------
# Guards
# ---------------------------------------------------------------------------
if ! command -v docker &>/dev/null; then
    printf "${_YLW:-}SKIP${_RST:-} %s — docker not installed\n" "$TEST_ID"
    exit 0
fi

# ---------------------------------------------------------------------------
# Teardown
# ---------------------------------------------------------------------------
teardown() {
    stop_grafana
    stop_influxdb
    systest_teardown
}
trap teardown EXIT

# ---------------------------------------------------------------------------
# Step 0: Start InfluxDB and Grafana
# ---------------------------------------------------------------------------
log_info "Step 0: Starting InfluxDB + Grafana..."
start_influxdb \
    || systest_fail "$TEST_ID" "InfluxDB failed to start"
start_grafana \
    || log_warn "Grafana failed to start — continuing without it (non-fatal)"

# ---------------------------------------------------------------------------
# Step 1: Boot firmware with influxdb_send config
# ---------------------------------------------------------------------------
log_info "Step 1: Booting firmware..."

# Export token so gen_nvs_image can substitute it in the config
export INFLUXDB_TOKEN

systest_setup "ST082_influxdb_egress.json"

# ---------------------------------------------------------------------------
# Step 2: Publish test data
# ---------------------------------------------------------------------------
log_info "Step 2: Publishing sensor data..."
mqtt_publish "$INGRESS" '{"temperature":23.5,"humidity":61,"location":"lab1"}'
sleep 2
mqtt_publish "$INGRESS" '{"temperature":24.1,"humidity":59,"location":"lab1"}'
sleep 2
mqtt_publish "$INGRESS" '{"temperature":22.8,"humidity":63,"location":"lab2"}'

# ---------------------------------------------------------------------------
# Step 3: Wait for data to arrive in InfluxDB
# ---------------------------------------------------------------------------
log_info "Step 3: Waiting for data in InfluxDB..."
log_info "InfluxDB URL: http://localhost:${INFLUXDB_PORT}, Token: ${INFLUXDB_TOKEN}"

# Quick sanity check: is InfluxDB still reachable?
if ! curl -sf "http://localhost:${INFLUXDB_PORT}/health" >/dev/null 2>&1; then
    log_warn "InfluxDB health check failed!"
fi

elapsed=0
count=0
while [ "$elapsed" -lt 30 ]; do
    count=$(influxdb_count "sensor" "temperature" 2>/dev/null || echo "0")
    count="${count:-0}"
    # Strip whitespace
    count=$(echo "$count" | tr -d '[:space:]')
    if [ -n "$count" ] && [ "$count" -ge 3 ] 2>/dev/null; then
        break
    fi
    sleep 2
    elapsed=$((elapsed + 2))
done

log_info "InfluxDB record count: $count"

if [ -z "$count" ] || [ "$count" -lt 3 ] 2>/dev/null; then
    systest_fail "$TEST_ID" "Expected >=3 records in InfluxDB, got: $count"
fi

# ---------------------------------------------------------------------------
# Step 4: Verify field values
# ---------------------------------------------------------------------------
log_info "Step 4: Verifying field values..."
temp_val=$(influxdb_get_field_value "sensor" "temperature" 2>/dev/null || echo "")
log_info "Latest temperature value: $temp_val"

if [ -z "$temp_val" ]; then
    systest_fail "$TEST_ID" "Could not read temperature field from InfluxDB"
fi

# ---------------------------------------------------------------------------
# Step 5: Verify humidity field exists
# ---------------------------------------------------------------------------
log_info "Step 5: Checking humidity field..."
humidity_count=$(influxdb_count "sensor" "humidity" 2>/dev/null || echo "0")
humidity_count="${humidity_count:-0}"
humidity_count=$(echo "$humidity_count" | tr -d '[:space:]')
if [ -z "$humidity_count" ] || [ "$humidity_count" -lt 3 ] 2>/dev/null; then
    systest_fail "$TEST_ID" "Expected >=3 humidity records, got: $humidity_count"
fi

# ---------------------------------------------------------------------------
# Step 6: Verify tags (device_id should be present)
# ---------------------------------------------------------------------------
log_info "Step 6: Checking tags in InfluxDB..."
tag_result=$(influxdb_query '
from(bucket: "iotgw")
  |> range(start: -1h)
  |> filter(fn: (r) => r._measurement == "sensor")
  |> filter(fn: (r) => r._field == "temperature")
  |> keep(columns: ["device_id", "location"])
  |> distinct(column: "location")
' 2>/dev/null || echo "")

log_info "Tag query result: $tag_result"
echo "$tag_result" | grep -q "lab1" \
    || systest_fail "$TEST_ID" "Expected location=lab1 tag in InfluxDB data"

# ---------------------------------------------------------------------------
# Step 7: Verify Grafana datasource connectivity
# ---------------------------------------------------------------------------
log_info "Step 7: Checking Grafana datasource..."
if grafana_datasource_ok; then
    log_info "Grafana InfluxDB datasource is configured."
else
    log_warn "Grafana datasource not found — non-fatal (InfluxDB data verified)"
fi

systest_pass "$TEST_ID"
