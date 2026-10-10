#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Rate-controlled MQTT message publisher for load testing.

Sends JSON payloads at a precise rate using paho-mqtt.
Each message: {"ts": <epoch_ms>, "seq": <N>, "value": <random_0_100>}

Supports two modes:
  - Sustained: fixed rate for a duration
  - Ramp: linearly increasing rate (start → max, stepping every N seconds)
"""

import argparse
import json
import random
import sys
import time

import paho.mqtt.client as mqtt


def parse_args():
    p = argparse.ArgumentParser(description="Load test MQTT sender")
    p.add_argument("--host", default="127.0.0.1", help="MQTT broker host")
    p.add_argument("--port", type=int, default=1883, help="MQTT broker port")
    p.add_argument("--topic", required=True, help="MQTT publish topic")
    p.add_argument("--qos", type=int, default=0, choices=[0, 1], help="MQTT QoS")
    p.add_argument("--output", help="JSONL output file for sent records")
    p.add_argument("--label", default="load", help="Label for log messages")

    # Sustained mode
    p.add_argument("--rate", type=float, help="Messages per second (sustained mode)")
    p.add_argument("--duration", type=float, help="Duration in seconds (sustained mode)")

    # Ramp mode
    p.add_argument("--ramp-start", type=float, help="Starting rate (msg/s)")
    p.add_argument("--ramp-step", type=float, help="Rate increase per step (msg/s)")
    p.add_argument("--ramp-step-duration", type=float, help="Seconds per step")
    p.add_argument("--ramp-max", type=float, help="Maximum rate (msg/s)")

    # Auth / TLS options
    p.add_argument("--username", help="MQTT username")
    p.add_argument("--password", help="MQTT password")
    p.add_argument("--cafile", help="CA cert file for TLS")
    p.add_argument("--certfile", help="Client cert file for mTLS")
    p.add_argument("--keyfile", help="Client key file for mTLS")

    return p.parse_args()


def send_at_rate(client, topic, qos, rate, duration, seq_start, records, label):
    """Send messages at a fixed rate for a given duration. Returns next seq number."""
    if rate <= 0 or duration <= 0:
        return seq_start

    interval = 1.0 / rate
    seq = seq_start
    deadline = time.perf_counter()
    end_time = time.perf_counter() + duration

    while time.perf_counter() < end_time:
        now_ms = time.time() * 1000
        payload = json.dumps({
            "ts": now_ms,
            "seq": seq,
            "value": round(random.uniform(0, 100), 3),
        })
        client.publish(topic, payload, qos=qos)
        records.append({"seq": seq, "ts_sent": now_ms, "rate": rate})
        seq += 1
        deadline += interval
        sleep_time = deadline - time.perf_counter()
        if sleep_time > 0:
            time.sleep(sleep_time)

    return seq


def main():
    args = parse_args()

    is_ramp = args.ramp_start is not None
    is_sustained = args.rate is not None

    if not is_ramp and not is_sustained:
        print("ERROR: specify --rate/--duration (sustained) or --ramp-* (ramp)", file=sys.stderr)
        sys.exit(1)

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    if args.username:
        client.username_pw_set(args.username, args.password)
    if args.cafile:
        client.tls_set(ca_certs=args.cafile,
                       certfile=args.certfile,
                       keyfile=args.keyfile)
    client.connect(args.host, args.port)
    client.loop_start()
    # Give the client a moment to connect
    time.sleep(0.5)

    records = []
    seq = 0

    if is_ramp:
        current_rate = args.ramp_start
        step_dur = args.ramp_step_duration
        step_inc = args.ramp_step
        max_rate = args.ramp_max

        print(f"[{args.label}] Ramp: {current_rate} → {max_rate} msg/s "
              f"(+{step_inc} every {step_dur}s)", file=sys.stderr)

        while current_rate <= max_rate:
            print(f"[{args.label}] Rate: {current_rate:.1f} msg/s", file=sys.stderr)
            seq = send_at_rate(client, args.topic, args.qos,
                               current_rate, step_dur, seq, records, args.label)
            current_rate += step_inc
    else:
        print(f"[{args.label}] Sustained: {args.rate} msg/s for {args.duration}s",
              file=sys.stderr)
        seq = send_at_rate(client, args.topic, args.qos,
                           args.rate, args.duration, 0, records, args.label)

    client.loop_stop()
    client.disconnect()

    print(f"[{args.label}] Sent {len(records)} messages", file=sys.stderr)

    if args.output:
        with open(args.output, "w") as f:
            for r in records:
                f.write(json.dumps(r) + "\n")
    else:
        for r in records:
            print(json.dumps(r))


if __name__ == "__main__":
    main()
