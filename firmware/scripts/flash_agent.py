#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
flash_agent.py — Host-side HTTP agent for macOS Docker test runs.

Docker Desktop on macOS cannot pass USB-serial devices into containers.
This agent runs on the macOS host and exposes a simple HTTP API so the
test runner container can:
  - Flash the NVS partition:    POST /flash/nvs    (body: raw .bin)
  - Flash the model partition:  POST /flash/model  (body: raw .bin)
  - Start serial monitor:       POST /monitor/start
  - Stop serial monitor:        POST /monitor/stop
  - Health check:               GET  /health

Environment variables (set by run_system_tests_docker.sh):
  DEVICE_PORT  — serial port path, e.g. /dev/cu.usbmodem101
  SERIAL_LOG   — path to write serial output (shared with container via volume)
  FLASH_AGENT_PORT — TCP port to listen on (default: 8766)
"""

import os
import sys
import subprocess
import tempfile
import threading
import time
from http.server import HTTPServer, BaseHTTPRequestHandler

DEVICE_PORT = os.environ.get("DEVICE_PORT", "")
SERIAL_LOG  = os.environ.get("SERIAL_LOG",  ".systest_tmp/serial.log")
AGENT_PORT  = int(os.environ.get("FLASH_AGENT_PORT", "8766"))

_monitor_proc: "subprocess.Popen | None" = None
_monitor_lock = threading.Lock()


def _flash(offset: str, data: bytes) -> tuple[int, str]:
    """Write *data* to the device at *offset* using esptool."""
    with tempfile.NamedTemporaryFile(suffix=".bin", delete=False) as f:
        f.write(data)
        tmp = f.name
    try:
        result = subprocess.run(
            ["esptool.py", "-p", DEVICE_PORT,
             "--before", "default_reset", "--after", "hard_reset",
             "write_flash", offset, tmp],
            capture_output=True, text=True
        )
        return result.returncode, result.stdout + result.stderr
    finally:
        os.unlink(tmp)


def _start_monitor() -> None:
    global _monitor_proc
    with _monitor_lock:
        if _monitor_proc and _monitor_proc.poll() is None:
            return
        os.makedirs(os.path.dirname(os.path.abspath(SERIAL_LOG)), exist_ok=True)
        open(SERIAL_LOG, "wb").close()  # truncate
        _monitor_proc = subprocess.Popen(
            [sys.executable, "-u", "-c", f"""
import serial, sys, time
MAX_RETRIES = 5
for attempt in range(MAX_RETRIES):
    try:
        s = serial.serial_for_url({DEVICE_PORT!r}, baudrate=115200, timeout=1)
        log = open({SERIAL_LOG!r}, 'ab')
        while True:
            line = s.readline()
            if line:
                log.write(line)
                log.flush()
    except Exception as e:
        if attempt < MAX_RETRIES - 1:
            time.sleep(1)
        else:
            raise
"""],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
        print(f"[agent] Serial monitor started (pid {_monitor_proc.pid})",
              file=sys.stderr, flush=True)


def _stop_monitor() -> None:
    global _monitor_proc
    with _monitor_lock:
        if _monitor_proc and _monitor_proc.poll() is None:
            _monitor_proc.terminate()
            _monitor_proc.wait(timeout=5)
            print("[agent] Serial monitor stopped", file=sys.stderr, flush=True)
        _monitor_proc = None


class _Handler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass  # suppress per-request access log

    def _read_body(self) -> bytes:
        n = int(self.headers.get("Content-Length", 0))
        return self.rfile.read(n) if n else b""

    def _reply(self, code: int, body: str) -> None:
        self.send_response(code)
        self.send_header("Content-Type", "text/plain")
        self.end_headers()
        self.wfile.write(body.encode())

    def do_GET(self):
        if self.path == "/health":
            self._reply(200, "ok")
        elif self.path == "/log":
            try:
                with open(SERIAL_LOG, "rb") as f:
                    data = f.read()
                self.send_response(200)
                self.send_header("Content-Type", "text/plain")
                self.end_headers()
                self.wfile.write(data)
            except FileNotFoundError:
                self._reply(200, "")
        else:
            self._reply(404, "not found")

    def do_POST(self):
        body = self._read_body()
        if self.path == "/flash/nvs":
            rc, out = _flash("0x9000", body)
            self._reply(200 if rc == 0 else 500, out)
        elif self.path == "/flash/model":
            rc, out = _flash("0x3C0000", body)
            self._reply(200 if rc == 0 else 500, out)
        elif self.path == "/monitor/start":
            _start_monitor()
            self._reply(200, "started")
        elif self.path == "/monitor/stop":
            _stop_monitor()
            self._reply(200, "stopped")
        else:
            self._reply(404, "not found")


def main():
    if not DEVICE_PORT:
        print("ERROR: DEVICE_PORT not set", file=sys.stderr)
        sys.exit(1)
    server = HTTPServer(("0.0.0.0", AGENT_PORT), _Handler)
    print(f"[agent] Flash agent listening on :{AGENT_PORT}", file=sys.stderr, flush=True)
    print(f"[agent] Device: {DEVICE_PORT}", file=sys.stderr, flush=True)
    print(f"[agent] Serial log: {SERIAL_LOG}", file=sys.stderr, flush=True)
    try:
        server.serve_forever()
    finally:
        _stop_monitor()


if __name__ == "__main__":
    main()
