#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# ST074 — mtconnect(mode=sample) → mqtt_pub with sequence tracking
# The device first polls /current to bootstrap the sequence number,
# then polls /sample?from=N&count=M on subsequent cycles. Verifies
# that data items arrive and that sequence tracking prevents duplicates.
#
# Requires device→host HTTP reachability (--flash mode).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

TEST_ID="ST074"
EGRESS="gw/st074/out"

teardown() { systest_teardown; }
trap teardown EXIT

# Start mock MTConnect agent on the HTTP_SERVER_PORT
log_info "Starting MTConnect mock agent on port $HTTP_SERVER_PORT..."
python3 "${SCRIPT_DIR}/mtconnect_mock_agent.py" "$HTTP_SERVER_PORT" \
    >"${SYSTEST_TMP}/mtconnect_mock.log" 2>&1 &
HTTP_SERVER_PID=$!
sleep 1
if ! kill -0 "$HTTP_SERVER_PID" 2>/dev/null; then
    systest_fail "$TEST_ID" "Failed to start MTConnect mock agent"
fi
log_info "MTConnect mock agent started (pid $HTTP_SERVER_PID)"

start_mqtt_broker

local_nvs_bin=$(gen_nvs_image "${SYSTEST_CONFIGS}/ST074_mtconnect_sample.json")
start_firmware "$local_nvs_bin"
wait_firmware_ready

# Collect multiple messages to verify sequence tracking works.
# Use mosquitto_sub with -C 3 to capture 3 messages.
recv_file="${SYSTEST_TMP}/mqtt_recv_st074.txt"
: > "$recv_file"
mosquitto_sub -h "$MQTT_HOST" -p "$MQTT_PORT" -t "$EGRESS" -C 3 -W 30 \
    > "$recv_file" 2>/dev/null &
MQTT_SUB_PID=$!
echo "$MQTT_SUB_PID" >> "${SYSTEST_TMP}/mqtt_sub_pids.txt"
sleep 3

# Wait for messages (up to 30s timeout set above)
elapsed=0
while [ "$elapsed" -lt 30 ]; do
    line_count=$(wc -l < "$recv_file" 2>/dev/null || echo 0)
    if [ "$line_count" -ge 3 ]; then
        break
    fi
    sleep 2
    elapsed=$((elapsed + 2))
done

line_count=$(wc -l < "$recv_file" 2>/dev/null || echo 0)
if [ "$line_count" -lt 2 ]; then
    systest_fail "$TEST_ID" "Expected at least 2 messages from sample mode, got $line_count"
fi

# Verify at least one message has SpindleSpeed
grep -q '"n":"SpindleSpeed"' "$recv_file" \
    || systest_fail "$TEST_ID" "Expected SpindleSpeed in sample output"

# Verify messages contain different values (sequence tracking produces new items)
values=$(grep -o '"v":"[^"]*"' "$recv_file" | sort -u | wc -l)
if [ "$values" -lt 2 ]; then
    systest_fail "$TEST_ID" "Expected distinct values across poll cycles, got: $(cat "$recv_file")"
fi

systest_pass "$TEST_ID"
