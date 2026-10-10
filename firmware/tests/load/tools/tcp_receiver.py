#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""TCP message receiver for load testing.

Listens on a TCP port and records each newline-delimited JSON message with
receive timestamps.  Output: JSONL with {"seq", "ts_sent", "ts_recv",
"latency_ms"} per message — same format as mqtt_receiver.py.
"""

import argparse
import json
import signal
import socket
import sys
import threading
import time


def parse_args():
    p = argparse.ArgumentParser(description="Load test TCP receiver")
    p.add_argument("--port", type=int, required=True, help="TCP listen port")
    p.add_argument("--output", help="JSONL output file (default: stdout)")
    p.add_argument("--duration", type=float, default=0,
                   help="Run for N seconds then exit (0 = indefinite)")
    return p.parse_args()


class TCPReceiver:
    def __init__(self, output_file):
        self.records = []
        self.output_file = output_file
        self.lock = threading.Lock()
        self.done = threading.Event()
        self.server_sock = None

    def handle_client(self, conn, addr):
        """Read newline-delimited JSON from a single TCP connection."""
        buf = b""
        try:
            while not self.done.is_set():
                try:
                    data = conn.recv(4096)
                except socket.timeout:
                    continue
                if not data:
                    break
                buf += data
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    ts_recv = time.time() * 1000
                    line = line.strip()
                    if not line:
                        continue
                    seq = -1
                    ts_sent = 0.0
                    latency_ms = None
                    try:
                        payload = json.loads(line.decode("utf-8", errors="replace"))
                        ts_sent = payload.get("ts", 0)
                        seq = payload.get("seq", -1)
                        if ts_sent > 0:
                            latency_ms = round(ts_recv - ts_sent, 3)
                    except (json.JSONDecodeError, UnicodeDecodeError):
                        pass
                    with self.lock:
                        self.records.append({
                            "seq": seq,
                            "ts_sent": ts_sent,
                            "ts_recv": ts_recv,
                            "latency_ms": latency_ms,
                        })
        finally:
            conn.close()

    def accept_loop(self, port):
        """Accept TCP connections and spawn a handler thread for each."""
        self.server_sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.server_sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.server_sock.settimeout(1.0)
        self.server_sock.bind(("0.0.0.0", port))
        self.server_sock.listen(4)
        print(f"[tcp_receiver] Listening on port {port}", file=sys.stderr)

        while not self.done.is_set():
            try:
                conn, addr = self.server_sock.accept()
                conn.settimeout(1.0)
                t = threading.Thread(target=self.handle_client, args=(conn, addr),
                                     daemon=True)
                t.start()
            except socket.timeout:
                continue
        self.server_sock.close()

    def write_output(self):
        with self.lock:
            records = list(self.records)
        if self.output_file:
            with open(self.output_file, "w") as f:
                for r in records:
                    f.write(json.dumps(r) + "\n")
        else:
            for r in records:
                print(json.dumps(r))
        print(f"[tcp_receiver] Wrote {len(records)} records", file=sys.stderr)


def main():
    args = parse_args()
    recv = TCPReceiver(args.output)

    def handle_signal(signum, frame):
        recv.done.set()

    signal.signal(signal.SIGTERM, handle_signal)
    signal.signal(signal.SIGINT, handle_signal)

    accept_thread = threading.Thread(target=recv.accept_loop, args=(args.port,),
                                     daemon=True)
    accept_thread.start()

    if args.duration > 0:
        recv.done.wait(timeout=args.duration)
        recv.done.set()
    else:
        recv.done.wait()

    accept_thread.join(timeout=3)
    recv.write_output()


if __name__ == "__main__":
    main()
