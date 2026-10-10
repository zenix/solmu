#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# influxdb_helpers.sh — Docker-based InfluxDB + Grafana for system/load tests.
#
# Provides start_influxdb / stop_influxdb / start_grafana / stop_grafana
# and query helpers.
#
# Exports:
#   INFLUXDB_URL          (http://HOST_IP:8086)
#   INFLUXDB_TOKEN        (auto-generated)
#   INFLUXDB_ORG          (iotgw-test)
#   INFLUXDB_BUCKET       (iotgw)
#   GRAFANA_URL           (http://HOST_IP:3000)
#
# Requires: docker

set -euo pipefail

INFLUXDB_CONTAINER_NAME="systest_influxdb"
GRAFANA_CONTAINER_NAME="systest_grafana"
INFLUXDB_TOKEN="iotgw-test-token-$(date +%s)"
INFLUXDB_ORG="iotgw-test"
INFLUXDB_BUCKET="iotgw"
INFLUXDB_PORT="${INFLUXDB_PORT:-8086}"
GRAFANA_PORT="${GRAFANA_PORT:-3000}"
INFLUXDB_URL=""
GRAFANA_URL=""

# start_influxdb
# Starts an InfluxDB v2 container pre-configured with org, bucket, and token.
start_influxdb() {
    INFLUXDB_URL="http://${HOST_IP}:${INFLUXDB_PORT}"

    log_info "Starting InfluxDB Docker container (port $INFLUXDB_PORT)..."

    # Remove any leftover container
    docker rm -f "$INFLUXDB_CONTAINER_NAME" 2>/dev/null || true

    docker run -d \
        --name "$INFLUXDB_CONTAINER_NAME" \
        -p "${INFLUXDB_PORT}:8086" \
        -e DOCKER_INFLUXDB_INIT_MODE=setup \
        -e DOCKER_INFLUXDB_INIT_USERNAME=admin \
        -e DOCKER_INFLUXDB_INIT_PASSWORD=adminpass123 \
        -e DOCKER_INFLUXDB_INIT_ORG="$INFLUXDB_ORG" \
        -e DOCKER_INFLUXDB_INIT_BUCKET="$INFLUXDB_BUCKET" \
        -e DOCKER_INFLUXDB_INIT_ADMIN_TOKEN="$INFLUXDB_TOKEN" \
        influxdb:2.7-alpine \
        >/dev/null 2>&1

    # Wait for InfluxDB to be ready
    local elapsed=0
    while [ "$elapsed" -lt 30 ]; do
        if curl -sf "http://localhost:${INFLUXDB_PORT}/health" 2>/dev/null | grep -q '"status":"pass"'; then
            log_info "InfluxDB ready at $INFLUXDB_URL"
            export INFLUXDB_URL INFLUXDB_TOKEN INFLUXDB_ORG INFLUXDB_BUCKET
            return 0
        fi
        sleep 1
        elapsed=$((elapsed + 1))
    done

    log_error "InfluxDB did not start within 30s"
    docker logs "$INFLUXDB_CONTAINER_NAME" 2>&1 | tail -20 >&2
    return 1
}

# stop_influxdb
# Removes the InfluxDB Docker container.
stop_influxdb() {
    docker rm -f "$INFLUXDB_CONTAINER_NAME" 2>/dev/null || true
    log_debug "InfluxDB container stopped."
}

# start_grafana
# Starts a Grafana container with InfluxDB pre-configured as a data source.
start_grafana() {
    GRAFANA_URL="http://${HOST_IP}:${GRAFANA_PORT}"

    log_info "Starting Grafana Docker container (port $GRAFANA_PORT)..."

    docker rm -f "$GRAFANA_CONTAINER_NAME" 2>/dev/null || true

    # Create a provisioning datasource config
    local ds_dir="${SYSTEST_TMP}/grafana_provisioning/datasources"
    mkdir -p "$ds_dir"
    cat > "${ds_dir}/influxdb.yml" <<DSEOF
apiVersion: 1
datasources:
  - name: InfluxDB
    type: influxdb
    access: proxy
    url: http://host.docker.internal:${INFLUXDB_PORT}
    jsonData:
      version: Flux
      organization: ${INFLUXDB_ORG}
      defaultBucket: ${INFLUXDB_BUCKET}
    secureJsonData:
      token: ${INFLUXDB_TOKEN}
    isDefault: true
DSEOF

    docker run -d \
        --name "$GRAFANA_CONTAINER_NAME" \
        -p "${GRAFANA_PORT}:3000" \
        --add-host=host.docker.internal:host-gateway \
        -e GF_SECURITY_ADMIN_PASSWORD=admin \
        -e GF_AUTH_ANONYMOUS_ENABLED=true \
        -v "${ds_dir}:/etc/grafana/provisioning/datasources:ro" \
        grafana/grafana:latest \
        >/dev/null 2>&1

    # Wait for Grafana to be ready
    local elapsed=0
    while [ "$elapsed" -lt 30 ]; do
        if curl -sf "http://localhost:${GRAFANA_PORT}/api/health" 2>/dev/null | grep -q '"database":"ok"'; then
            log_info "Grafana ready at $GRAFANA_URL"
            export GRAFANA_URL
            return 0
        fi
        sleep 1
        elapsed=$((elapsed + 1))
    done

    log_error "Grafana did not start within 30s"
    docker logs "$GRAFANA_CONTAINER_NAME" 2>&1 | tail -20 >&2
    return 1
}

# stop_grafana
# Removes the Grafana Docker container.
stop_grafana() {
    docker rm -f "$GRAFANA_CONTAINER_NAME" 2>/dev/null || true
    log_debug "Grafana container stopped."
}

# influxdb_query <flux_query>
# Executes a Flux query against InfluxDB and prints the CSV result.
influxdb_query() {
    local query="$1"
    curl -sf \
        "http://localhost:${INFLUXDB_PORT}/api/v2/query?org=${INFLUXDB_ORG}" \
        -H "Authorization: Token ${INFLUXDB_TOKEN}" \
        -H "Content-Type: application/vnd.flux" \
        -H "Accept: application/csv" \
        -d "$query"
}

# influxdb_count <measurement> [field]
# Returns the number of records for a given measurement (and optional field).
influxdb_count() {
    local measurement="$1"
    local field="${2:-}"
    local filter=""
    if [ -n "$field" ]; then
        filter='|> filter(fn: (r) => r._field == "'"$field"'")'
    fi
    # Use Python to parse the annotated CSV reliably
    local result
    result=$(influxdb_query "
from(bucket: \"${INFLUXDB_BUCKET}\")
  |> range(start: -1h)
  |> filter(fn: (r) => r._measurement == \"${measurement}\")
  ${filter}
  |> group()
  |> count()
")
    log_debug "influxdb_count raw result: $(echo "$result" | head -20)"
    # Parse: skip annotation lines (^#) and header, extract _value column
    echo "$result" | python3 -c "
import sys, csv, io
data = sys.stdin.read()
lines = [l for l in data.splitlines() if l and not l.startswith('#')]
if len(lines) < 2:
    print('0')
else:
    reader = csv.DictReader(io.StringIO('\n'.join(lines)))
    total = 0
    for row in reader:
        v = row.get('_value', '0')
        try:
            total += int(v)
        except (ValueError, TypeError):
            pass
    print(total)
" 2>/dev/null || echo "0"
}

# influxdb_get_field_value <measurement> <field>
# Returns the latest value for a given measurement and field.
influxdb_get_field_value() {
    local measurement="$1"
    local field="$2"
    local result
    result=$(influxdb_query "
from(bucket: \"${INFLUXDB_BUCKET}\")
  |> range(start: -1h)
  |> filter(fn: (r) => r._measurement == \"${measurement}\")
  |> filter(fn: (r) => r._field == \"${field}\")
  |> last()
")
    echo "$result" | python3 -c "
import sys, csv, io
data = sys.stdin.read()
lines = [l for l in data.splitlines() if l and not l.startswith('#')]
if len(lines) < 2:
    print('')
else:
    reader = csv.DictReader(io.StringIO('\n'.join(lines)))
    for row in reader:
        v = row.get('_value', '')
        if v:
            print(v)
            break
    else:
        print('')
" 2>/dev/null || echo ""
}

# grafana_datasource_ok
# Returns 0 if the Grafana InfluxDB datasource is configured and reachable.
grafana_datasource_ok() {
    local result
    result=$(curl -sf "http://localhost:${GRAFANA_PORT}/api/datasources" \
        -H "Authorization: Basic YWRtaW46YWRtaW4=" 2>/dev/null || echo "[]")
    echo "$result" | grep -q "InfluxDB"
}
