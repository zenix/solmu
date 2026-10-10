#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Compute HMAC-SHA256 for IoT gateway auth tests.

Usage:
    python3 hmac_tool.py <message>

The PSK key is read from .psk_key (hex-encoded) in the same directory,
or from the PSK_KEY_FILE environment variable.

Output: lowercase hex HMAC-SHA256 digest (64 chars).
"""
import hmac
import hashlib
import sys
import os


def load_key(key_file):
    """Load a hex-encoded key from file and return raw bytes."""
    with open(key_file) as f:
        return bytes.fromhex(f.read().strip())


def compute_hmac(key_bytes, message):
    """Compute HMAC-SHA256 and return lowercase hex digest."""
    return hmac.new(key_bytes, message.encode(), hashlib.sha256).hexdigest()


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print(f"Usage: {sys.argv[0]} <message>", file=sys.stderr)
        sys.exit(1)

    device = os.environ.get("DEVICE_SHORTNAME", "default")
    key_file = os.environ.get(
        "PSK_KEY_FILE",
        os.path.join(os.path.dirname(os.path.abspath(__file__)),
                     "devices", device, ".psk_key"),
    )

    if not os.path.isfile(key_file):
        print(f"Error: key file not found: {key_file}", file=sys.stderr)
        print(f"Create it with: echo '<slot4_hex>' > tests/system/devices/{device}/.psk_key",
              file=sys.stderr)
        sys.exit(1)

    key = load_key(key_file)
    print(compute_hmac(key, sys.argv[1]))
