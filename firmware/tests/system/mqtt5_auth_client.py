#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""MQTT 5.0 Enhanced Authentication client for IoT gateway system tests.

Implements the IOTGW-HMAC-SHA256 challenge-response authentication:
  1. CONNECT with auth_method="IOTGW-HMAC-SHA256", auth_data=device_id
  2. Receive AUTH(Continue) with 32-byte challenge
  3. Send AUTH(Continue) with HMAC-SHA256(psk, challenge)
  4. Receive CONNACK(Success)
  5. Send PUBLISH with test payload
  6. Send DISCONNECT
"""
import argparse
import hashlib
import hmac
import socket
import struct
import sys
import os


# MQTT 5.0 packet type constants
MQTT_CONNECT    = 0x10
MQTT_CONNACK    = 0x20
MQTT_PUBLISH    = 0x30
MQTT_DISCONNECT = 0xE0
MQTT_AUTH       = 0xF0

# MQTT 5.0 reason codes
RC_SUCCESS       = 0x00
RC_CONTINUE_AUTH = 0x18
RC_NOT_AUTHORIZED = 0x87

# MQTT 5.0 property IDs
PROP_AUTH_METHOD = 0x15
PROP_AUTH_DATA   = 0x16

AUTH_METHOD = "IOTGW-HMAC-SHA256"


def encode_varlen(value):
    """Encode a variable-length integer per MQTT spec."""
    result = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        if value > 0:
            byte |= 0x80
        result.append(byte)
        if value == 0:
            break
    return bytes(result)


def decode_varlen(data, offset):
    """Decode a variable-length integer. Returns (value, bytes_consumed)."""
    value = 0
    shift = 0
    for i in range(4):
        if offset + i >= len(data):
            raise ValueError("Incomplete varlen")
        byte = data[offset + i]
        value |= (byte & 0x7F) << shift
        shift += 7
        if not (byte & 0x80):
            return value, i + 1
    raise ValueError("Malformed varlen")


def encode_utf8_string(s):
    """Encode a UTF-8 string with 2-byte length prefix."""
    encoded = s.encode("utf-8")
    return struct.pack("!H", len(encoded)) + encoded


def encode_binary(data):
    """Encode binary data with 2-byte length prefix."""
    return struct.pack("!H", len(data)) + data


def build_connect(device_id):
    """Build MQTT 5.0 CONNECT with Enhanced Auth properties."""
    # Variable header
    protocol_name = encode_utf8_string("MQTT")
    protocol_level = bytes([5])  # MQTT 5.0
    connect_flags = bytes([0x02])  # Clean Start
    keep_alive = struct.pack("!H", 60)

    # Connect properties: auth_method + auth_data
    props = bytearray()
    # Auth Method property
    props.append(PROP_AUTH_METHOD)
    props += encode_utf8_string(AUTH_METHOD)
    # Auth Data property (device_id as bytes)
    props.append(PROP_AUTH_DATA)
    props += encode_binary(device_id.encode("utf-8"))

    props_encoded = encode_varlen(len(props)) + bytes(props)

    # Payload: Client ID
    client_id = encode_utf8_string(f"iotgw-test-{device_id}")

    var_header = protocol_name + protocol_level + connect_flags + keep_alive + props_encoded
    payload = client_id

    remaining = var_header + payload
    packet = bytes([MQTT_CONNECT]) + encode_varlen(len(remaining)) + remaining
    return packet


def build_auth_response(hmac_response):
    """Build AUTH(Continue) packet with HMAC response."""
    # Properties: auth_method + auth_data
    props = bytearray()
    props.append(PROP_AUTH_METHOD)
    props += encode_utf8_string(AUTH_METHOD)
    props.append(PROP_AUTH_DATA)
    props += encode_binary(hmac_response)

    # Variable header: reason code + properties
    var_header = bytes([RC_CONTINUE_AUTH]) + encode_varlen(len(props)) + bytes(props)

    packet = bytes([MQTT_AUTH]) + encode_varlen(len(var_header)) + var_header
    return packet


def build_publish(topic, payload, qos=0):
    """Build a PUBLISH packet (QoS 0)."""
    flags = 0x00  # QoS 0, no retain, no dup
    topic_encoded = encode_utf8_string(topic)

    # MQTT 5.0: publish properties (empty)
    props = encode_varlen(0)

    remaining = topic_encoded + props + payload.encode("utf-8")
    packet = bytes([MQTT_PUBLISH | flags]) + encode_varlen(len(remaining)) + remaining
    return packet


def build_disconnect():
    """Build a DISCONNECT packet."""
    # Reason code 0x00 (Normal), no properties
    return bytes([MQTT_DISCONNECT, 0x01, 0x00])


def recv_packet(sock):
    """Receive one MQTT packet. Returns (packet_type, payload_bytes)."""
    # Read fixed header byte
    header = sock.recv(1)
    if not header:
        raise ConnectionError("Connection closed")
    ptype = header[0]

    # Read remaining length
    remaining = 0
    shift = 0
    for _ in range(4):
        b = sock.recv(1)
        if not b:
            raise ConnectionError("Connection closed during varlen")
        byte = b[0]
        remaining |= (byte & 0x7F) << shift
        shift += 7
        if not (byte & 0x80):
            break

    # Read remaining bytes
    payload = bytearray()
    while len(payload) < remaining:
        chunk = sock.recv(remaining - len(payload))
        if not chunk:
            raise ConnectionError("Connection closed during payload")
        payload.extend(chunk)

    return ptype, bytes(payload)


def parse_auth_properties(data):
    """Parse AUTH packet properties for auth_method and auth_data."""
    auth_method = None
    auth_data = None

    # Skip reason code
    if len(data) < 1:
        return auth_method, auth_data
    pos = 1  # reason code

    # Properties length
    props_len, vl_bytes = decode_varlen(data, pos)
    pos += vl_bytes
    props_end = pos + props_len

    while pos < props_end:
        prop_id = data[pos]
        pos += 1

        if prop_id == PROP_AUTH_METHOD:
            slen = struct.unpack("!H", data[pos:pos + 2])[0]
            pos += 2
            auth_method = data[pos:pos + slen].decode("utf-8")
            pos += slen
        elif prop_id == PROP_AUTH_DATA:
            dlen = struct.unpack("!H", data[pos:pos + 2])[0]
            pos += 2
            auth_data = bytes(data[pos:pos + dlen])
            pos += dlen
        else:
            # Skip unknown property (assume length-prefixed)
            skip_len = struct.unpack("!H", data[pos:pos + 2])[0]
            pos += 2 + skip_len

    return auth_method, auth_data


def main():
    parser = argparse.ArgumentParser(description="MQTT 5.0 Enhanced Auth client")
    parser.add_argument("--host", required=True, help="Broker host")
    parser.add_argument("--port", type=int, required=True, help="Broker port")
    parser.add_argument("--device-id", required=True, help="Device identifier")
    parser.add_argument("--key-file", required=True, help="Path to hex-encoded PSK key file")
    parser.add_argument("--topic", required=True, help="PUBLISH topic")
    parser.add_argument("--payload", required=True, help="PUBLISH payload")
    parser.add_argument("--timeout", type=int, default=10, help="Socket timeout (seconds)")
    args = parser.parse_args()

    # Load PSK key
    if not os.path.isfile(args.key_file):
        print(f"Error: key file not found: {args.key_file}", file=sys.stderr)
        sys.exit(1)

    with open(args.key_file) as f:
        psk_key = bytes.fromhex(f.read().strip())

    # Connect
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.settimeout(args.timeout)
    try:
        sock.connect((args.host, args.port))
    except (socket.error, OSError) as e:
        print(f"TCP connect failed: {e}", file=sys.stderr)
        sys.exit(1)

    try:
        # Step 1: Send CONNECT with Enhanced Auth
        sock.sendall(build_connect(args.device_id))

        # Step 2: Receive AUTH(Continue) with challenge
        ptype, payload = recv_packet(sock)
        if (ptype & 0xF0) != MQTT_AUTH:
            # Might be CONNACK with error
            if (ptype & 0xF0) == MQTT_CONNACK:
                rc = payload[1] if len(payload) > 1 else 0xFF
                print(f"CONNACK received (rc=0x{rc:02x}) instead of AUTH challenge", file=sys.stderr)
                sys.exit(1 if rc != RC_SUCCESS else 0)
            print(f"Expected AUTH, got 0x{ptype:02x}", file=sys.stderr)
            sys.exit(1)

        auth_method, challenge = parse_auth_properties(payload)
        if not challenge or len(challenge) != 32:
            print(f"Invalid challenge length: {len(challenge) if challenge else 0}", file=sys.stderr)
            sys.exit(1)

        # Step 3: Compute HMAC and send AUTH response
        hmac_response = hmac.new(psk_key, challenge, hashlib.sha256).digest()
        sock.sendall(build_auth_response(hmac_response))

        # Step 4: Receive CONNACK
        ptype, payload = recv_packet(sock)
        if (ptype & 0xF0) != MQTT_CONNACK:
            print(f"Expected CONNACK, got 0x{ptype:02x}", file=sys.stderr)
            sys.exit(1)

        # CONNACK: session_present(1) + reason_code(1) + properties
        if len(payload) < 2:
            print("Malformed CONNACK", file=sys.stderr)
            sys.exit(1)

        connack_rc = payload[1]
        if connack_rc != RC_SUCCESS:
            print(f"CONNACK rejected: rc=0x{connack_rc:02x}", file=sys.stderr)
            sys.exit(1)

        # Step 5: Send PUBLISH
        sock.sendall(build_publish(args.topic, args.payload))

        # Brief delay for the broker to process
        import time
        time.sleep(0.5)

        # Step 6: Send DISCONNECT
        sock.sendall(build_disconnect())

    except (socket.timeout, ConnectionError) as e:
        print(f"Protocol error: {e}", file=sys.stderr)
        sys.exit(1)
    finally:
        sock.close()

    print(f"OK: Enhanced Auth succeeded for device '{args.device_id}'")


if __name__ == "__main__":
    main()
