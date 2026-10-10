#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""MQTT message receiver for load testing.

Subscribes to a topic and records each received message with timestamps.
Output: JSONL with {"seq", "ts_sent", "ts_recv", "latency_ms"} per message.
"""

import argparse
import json
import signal
import sys
import threading
import time

import paho.mqtt.client as mqtt


def parse_args():
    p = argparse.ArgumentParser(description="Load test MQTT receiver")
    p.add_argument("--host", default="127.0.0.1", help="MQTT broker host")
    p.add_argument("--port", type=int, default=1883, help="MQTT broker port")
    p.add_argument("--topic", required=True, help="MQTT subscribe topic")
    p.add_argument("--output", help="JSONL output file (default: stdout)")
    p.add_argument("--duration", type=float, default=0,
                   help="Run for N seconds then exit (0 = indefinite)")
    p.add_argument("--count", type=int, default=0,
                   help="Exit after receiving N messages (0 = unlimited)")

    # Auth / TLS options
    p.add_argument("--username", help="MQTT username")
    p.add_argument("--password", help="MQTT password")
    p.add_argument("--cafile", help="CA cert file for TLS")
    p.add_argument("--certfile", help="Client cert file for mTLS")
    p.add_argument("--keyfile", help="Client key file for mTLS")

    return p.parse_args()


class Receiver:
    def __init__(self, output_file, max_count):
        self.records = []
        self.output_file = output_file
        self.max_count = max_count
        self.lock = threading.Lock()
        self.done = threading.Event()

    def on_connect(self, client, userdata, flags, reason_code, properties=None):
        print(f"[receiver] Connected (rc={reason_code})", file=sys.stderr)

    def on_message(self, client, userdata, msg):
        ts_recv = time.time() * 1000

        seq = -1
        ts_sent = 0.0
        latency_ms = None

        try:
            # Use raw_decode to handle payloads with trailing binary data
            # (e.g. sign_payload appends a 64-byte ECDSA signature after JSON)
            text = msg.payload.decode("utf-8", errors="replace")
            payload, _ = json.JSONDecoder().raw_decode(text)
            ts_sent = payload.get("ts", 0)
            seq = payload.get("seq", -1)
            if ts_sent > 0:
                latency_ms = round(ts_recv - ts_sent, 3)
        except (json.JSONDecodeError, UnicodeDecodeError, ValueError, TypeError):
            pass

        record = {
            "seq": seq,
            "ts_sent": ts_sent,
            "ts_recv": ts_recv,
            "latency_ms": latency_ms,
        }

        with self.lock:
            self.records.append(record)
            count = len(self.records)

        if self.max_count > 0 and count >= self.max_count:
            self.done.set()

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

        print(f"[receiver] Wrote {len(records)} records", file=sys.stderr)


def main():
    args = parse_args()
    recv = Receiver(args.output, args.count)

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    client.on_connect = recv.on_connect
    client.on_message = recv.on_message

    if args.username:
        client.username_pw_set(args.username, args.password)
    if args.cafile:
        client.tls_set(ca_certs=args.cafile,
                       certfile=args.certfile,
                       keyfile=args.keyfile)

    client.connect(args.host, args.port)
    client.subscribe(args.topic, qos=0)
    client.loop_start()

    def handle_signal(signum, frame):
        recv.done.set()

    signal.signal(signal.SIGTERM, handle_signal)
    signal.signal(signal.SIGINT, handle_signal)

    if args.duration > 0:
        recv.done.wait(timeout=args.duration)
    else:
        recv.done.wait()

    client.loop_stop()
    client.disconnect()
    recv.write_output()


if __name__ == "__main__":
    main()
