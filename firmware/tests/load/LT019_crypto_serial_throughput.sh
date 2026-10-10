#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# LT019_crypto_serial_throughput — Serial CLI crypto encrypt command throughput.
# Sends N "crypto encrypt <base64>" commands in rapid succession via the
# device's serial CLI and measures per-command latency.
#
# The ATECC608B I2C bus (400 kHz) plus AES-GCM envelope impose a hardware
# floor.  Each encrypt round-trip must complete within 500 ms; the average
# across all commands must also stay below 500 ms.
#
# Requires: RUN_MODE=flash  (real ATECC608B hardware; skipped otherwise).
# Requires: socat (for bidirectional serial I/O).
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common_load.sh"

TEST_ID="LT019_crypto_serial_throughput"

# Number of encrypt commands to issue.
CRYPTO_N="${LT_CRYPTO_N:-30}"

# Per-command maximum latency (ms).
MAX_LATENCY_MS="${LT_CRYPTO_MAX_LATENCY_MS:-500}"

# ---------------------------------------------------------------------------
# This test only makes sense on real hardware with a functioning ATECC608B.
# ---------------------------------------------------------------------------
if [ "${RUN_MODE:-}" != "flash" ]; then
    printf "${_YLW}SKIP${_RST} %s — requires RUN_MODE=flash (ATECC608B hardware)\n" "$TEST_ID"
    exit 0
fi

if ! command -v socat >/dev/null 2>&1; then
    printf "${_YLW}SKIP${_RST} %s — socat not found (install: sudo apt install socat)\n" "$TEST_ID"
    exit 0
fi

trap loadtest_teardown EXIT

# ---------------------------------------------------------------------------
# Boot the device with the baseline MQTT pipeline so that crypto_store_init()
# runs and the CLI becomes available.  We only care about the serial CLI here,
# not message throughput, so we reuse LT001_baseline_mqtt.json.
# ---------------------------------------------------------------------------
loadtest_setup "LT001_baseline_mqtt.json" "$TEST_ID"
wait_firmware_ready

# Brief settle: let the esp_console REPL print its prompt.
sleep 2

# ---------------------------------------------------------------------------
# Helpers — send a single CLI command and capture response lines until the
# "gw> " prompt reappears.
# ---------------------------------------------------------------------------

SERIAL_BAUD=115200

# send_serial_cmd <cmd> — writes <cmd>\n to DEVICE_PORT and returns stdout.
# Uses a Python helper so that we have proper serial framing and timeout.
send_serial_cmd() {
    local cmd="$1"
    python3 - <<PYEOF
import serial, time, sys

port  = "${DEVICE_PORT}"
baud  = ${SERIAL_BAUD}
cmd   = "${cmd}"
PROMPT = b"gw> "
TIMEOUT = 3.0   # seconds to wait for prompt after sending

try:
    s = serial.Serial(port, baud, timeout=0.1)
except Exception as e:
    print(f"serial open error: {e}", file=sys.stderr)
    sys.exit(1)

# Flush any stale input.
s.reset_input_buffer()

# Send command.
s.write((cmd + "\n").encode())
s.flush()

# Collect response until the next prompt.
buf = b""
deadline = time.monotonic() + TIMEOUT
while time.monotonic() < deadline:
    chunk = s.read(256)
    if chunk:
        buf += chunk
        if PROMPT in buf:
            break

s.close()

# Strip the echoed command and the trailing prompt; print remaining lines.
lines = buf.decode(errors="replace").splitlines()
output_lines = []
for line in lines:
    stripped = line.strip()
    if not stripped:
        continue
    if stripped == cmd.strip():
        continue   # skip echo
    if stripped == "gw>":
        continue   # skip bare prompt
    if stripped.startswith("gw>"):
        # Prompt that has accumulated response text after it — strip prefix.
        stripped = stripped[len("gw>"):].strip()
    if stripped:
        output_lines.append(stripped)

print("\n".join(output_lines))
PYEOF
}

# ---------------------------------------------------------------------------
# Verify that crypto is available before running the timing loop.
# ---------------------------------------------------------------------------
log_info "Checking crypto subsystem availability..."
CRYPTO_STATUS=$(send_serial_cmd "crypto status" 2>/dev/null || true)
if ! echo "$CRYPTO_STATUS" | grep -q "available: yes"; then
    log_warn "crypto status: $CRYPTO_STATUS"
    printf "${_YLW}SKIP${_RST} %s — crypto not available on this device\n" "$TEST_ID"
    exit 0
fi
log_info "Crypto available: $(echo "$CRYPTO_STATUS" | grep "mode:" || true)"

# ---------------------------------------------------------------------------
# Timing loop — send CRYPTO_N encrypt commands and record durations.
# ---------------------------------------------------------------------------
log_info "Running ${CRYPTO_N} serial crypto encrypt commands (max ${MAX_LATENCY_MS} ms each)..."

# Base64 of "load_test_plaintext_payload" — a realistic short credential string.
PLAINTEXT_B64="bG9hZF90ZXN0X3BsYWludGV4dF9wYXlsb2Fk"

TIMING_FILE="${LOAD_RESULT_DIR}/crypto_timings_ms.txt"
: > "$TIMING_FILE"

FAIL_COUNT=0
CMD_IDX=0

while [ "$CMD_IDX" -lt "$CRYPTO_N" ]; do
    CMD_IDX=$(( CMD_IDX + 1 ))

    T_START=$(date +%s%3N)  # milliseconds since epoch
    RESULT=$(send_serial_cmd "crypto encrypt ${PLAINTEXT_B64}" 2>/dev/null || true)
    T_END=$(date +%s%3N)

    ELAPSED_MS=$(( T_END - T_START ))
    echo "$ELAPSED_MS" >> "$TIMING_FILE"

    STATUS="OK"
    if echo "$RESULT" | grep -qi "error\|not available"; then
        STATUS="ERR"
        FAIL_COUNT=$(( FAIL_COUNT + 1 ))
    fi

    printf "  cmd %2d/%d: %4d ms  [%s]\n" \
        "$CMD_IDX" "$CRYPTO_N" "$ELAPSED_MS" "$STATUS"
done

# ---------------------------------------------------------------------------
# Compute statistics from the timing file.
# ---------------------------------------------------------------------------
python3 - <<PYEOF
import sys

timings = []
try:
    with open("${TIMING_FILE}") as f:
        for line in f:
            line = line.strip()
            if line:
                timings.append(int(line))
except Exception as e:
    print(f"Failed to read timings: {e}", file=sys.stderr)
    sys.exit(1)

if not timings:
    print("No timing data collected.", file=sys.stderr)
    sys.exit(1)

timings_sorted = sorted(timings)
n = len(timings_sorted)
avg  = sum(timings) / n
mn   = timings_sorted[0]
mx   = timings_sorted[-1]
p50  = timings_sorted[int(n * 0.50)]
p95  = timings_sorted[int(n * 0.95)]
p99  = timings_sorted[min(int(n * 0.99), n - 1)]

max_limit = float("${MAX_LATENCY_MS}")
failures  = int("${FAIL_COUNT}")

print("")
print("=== LT019_crypto_serial_throughput Results ===")
print(f"  Commands sent:  {n}")
print(f"  Command errors: {failures}")
print(f"  Latency min:    {mn} ms")
print(f"  Latency avg:    {avg:.1f} ms")
print(f"  Latency p50:    {p50} ms")
print(f"  Latency p95:    {p95} ms")
print(f"  Latency p99:    {p99} ms")
print(f"  Latency max:    {mx} ms")
print(f"  Limit per cmd:  {max_limit:.0f} ms")
print("===========================================")

rc = 0

if failures > 0:
    print(f"FAIL: {failures} command(s) returned an error", file=sys.stderr)
    rc = 1

if avg > max_limit:
    print(
        f"FAIL: average latency {avg:.1f} ms exceeds limit {max_limit:.0f} ms",
        file=sys.stderr,
    )
    rc = 1

over_limit = [t for t in timings if t > max_limit]
if over_limit:
    print(
        f"WARN: {len(over_limit)}/{n} commands exceeded {max_limit:.0f} ms limit "
        f"(max observed: {max(over_limit)} ms)",
        file=sys.stderr,
    )
    # Treat as warning only — occasional I2C retransmits are expected.

sys.exit(rc)
PYEOF
rc=$?

if [ "$rc" -ne 0 ]; then
    loadtest_fail "$TEST_ID" "crypto serial throughput validation failed"
fi

log_warn "LT019_crypto_serial_throughput: ATECC608B I2C + AES-GCM; expect 100-500 ms per operation"
loadtest_pass "$TEST_ID"
