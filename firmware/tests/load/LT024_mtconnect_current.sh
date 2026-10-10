#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT024 — mtconnect(mode=current, 500ms) → mqtt_pub (sustained polling)
# The device polls a mock MTConnect agent at 2 Hz in /current mode.
# Host measures items served by the mock vs items received on MQTT egress.
#
# Flash-mode only: requires device→host HTTP reachability.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT024"
EGRESS_TOPIC="gw/lt024/out"
MOCK_AGENT_PORT="${HTTP_SERVER_PORT}"
STATS_FILE=""

if [ "${RUN_MODE:-flash}" != "flash" ]; then
    printf "${_YLW}SKIP${_RST} %s — requires --flash mode (mtconnect needs device→host)\n" "$TEST_ID"
    exit 0
fi

lt024_teardown() {
    set +e
    # Stop mock agent (uses HTTP_SERVER_PID, cleaned up by systest_teardown)
    loadtest_teardown
    # Clean up stats file variable (file itself stays for post-mortem)
    set -e
}
trap lt024_teardown EXIT

# Start mock MTConnect agent with stats logging
log_info "Starting MTConnect mock agent on port $MOCK_AGENT_PORT..."
STATS_FILE="${LOAD_RESULT_DIR:-/tmp}/.mtconnect_stats_lt024.jsonl"
# Need LOAD_RESULT_DIR set before starting the mock — defer until after loadtest_setup

loadtest_setup "LT024_mtconnect_current.json" "$TEST_ID"

# Now LOAD_RESULT_DIR is set — start mock agent
STATS_FILE="${LOAD_RESULT_DIR}/mock_agent_stats.jsonl"
python3 "${SYSTEST_DIR}/mtconnect_mock_agent.py" "$MOCK_AGENT_PORT" \
    --stats-file "$STATS_FILE" \
    >"${LOAD_RESULT_DIR}/mtconnect_mock.log" 2>&1 &
HTTP_SERVER_PID=$!
sleep 1
if ! kill -0 "$HTTP_SERVER_PID" 2>/dev/null; then
    loadtest_fail "$TEST_ID" "Failed to start MTConnect mock agent"
fi
log_info "MTConnect mock agent started (pid $HTTP_SERVER_PID)"

wait_firmware_ready

# Get device IP from serial log
DEVICE_IP=""
for i in $(seq 1 30); do
    DEVICE_IP=$(grep -aoE 'ip:[0-9.]+' "$SERIAL_LOG" 2>/dev/null | tail -1 | cut -d: -f2 || true)
    [ -n "$DEVICE_IP" ] && break
    sleep 1
done
if [ -z "$DEVICE_IP" ]; then
    loadtest_fail "$TEST_ID" "Could not detect device IP"
fi

# Warmup — let device poll for a few seconds to stabilize
log_info "Warmup: ${LOAD_WARMUP_S}s (device polls mock agent autonomously)"
sleep "$LOAD_WARMUP_S"
sleep 2

# Start MQTT receiver for egress AFTER warmup so it only captures sustained phase
local_recv_dur=$(( LOAD_DURATION_S + 30 ))
python3 "${LOAD_TOOLS}/mqtt_receiver.py" \
    --host "$MQTT_HOST" --port "$MQTT_PORT" \
    --topic "$EGRESS_TOPIC" \
    --output "${LOAD_RESULT_DIR}/sustained_recv.jsonl" \
    --duration "$local_recv_dur" \
    > "${LOAD_RESULT_DIR}/receiver.log" 2>&1 &
LOAD_RECV_PID=$!
sleep 1

# Verify receiver is alive
if ! kill -0 "$LOAD_RECV_PID" 2>/dev/null; then
    log_error "MQTT receiver died on startup — see ${LOAD_RESULT_DIR}/receiver.log"
    cat "${LOAD_RESULT_DIR}/receiver.log" >&2 2>/dev/null || true
    loadtest_fail "$TEST_ID" "MQTT receiver crashed (missing paho-mqtt?)"
fi

# Record sustained phase start time (epoch seconds) for stats filtering
SUSTAINED_START=$(python3 -c "import time; print(time.time())")

# Sustained load — device polls autonomously at interval_ms=500 (2 Hz)
log_info "Sustained polling: ${LOAD_DURATION_S}s (device-initiated at ~2 polls/s)"
sleep "$LOAD_DURATION_S"

# Drain
sleep "$LOAD_DRAIN_S"
kill "$LOAD_RECV_PID" 2>/dev/null || true
wait "$LOAD_RECV_PID" 2>/dev/null || true
LOAD_RECV_PID=""

# Synthesize sent JSONL from mock agent stats for report_generator compatibility.
# Only include stats from the sustained phase (skip warmup requests).
python3 -c "
import json, sys
seq = 0
start = ${SUSTAINED_START}
with open('${STATS_FILE}') as sf, open('${LOAD_RESULT_DIR}/sustained_sent.jsonl', 'w') as out:
    for line in sf:
        line = line.strip()
        if not line:
            continue
        r = json.loads(line)
        if r['wall_ts'] < start:
            continue
        ts_ms = r['wall_ts'] * 1000
        for i in range(r.get('items_served', 1)):
            out.write(json.dumps({'seq': seq, 'ts_sent': ts_ms}) + '\n')
            seq += 1
print(f'[LT024] Synthesized {seq} sent records from mock agent stats', file=sys.stderr)
"

compute_metrics "sustained"
validate_load_results "sustained" || loadtest_fail "$TEST_ID" "result validation failed"
loadtest_pass "$TEST_ID"
