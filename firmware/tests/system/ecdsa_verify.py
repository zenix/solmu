#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Verify ECDSA P-256 signature appended by the sign_payload transform.

The sign_payload firmware transform appends a raw 64-byte ECDSA-P256
signature (R || S, big-endian) to the message payload.  This script
reads the captured output, splits payload from signature, and verifies
the signature against the ATECC608B slot 0 public key.

Usage:
    python3 ecdsa_verify.py <data_file> [pubkey_file]

    data_file   — file containing payload + 64-byte signature (raw bytes)
    pubkey_file — hex-encoded 64-byte public key (32 X + 32 Y),
                  defaults to tests/system/.ecdsa_pubkey

On success, prints the extracted payload to stdout and exits 0.
On failure, prints an error and exits 1.
"""
import sys
import os
import hashlib

from cryptography.hazmat.primitives.asymmetric import ec, utils
from cryptography.hazmat.primitives import hashes


SIGNATURE_LEN = 64  # 32-byte R + 32-byte S


def load_pubkey(pubkey_file):
    """Load a raw 64-byte P-256 public key from a hex file."""
    with open(pubkey_file) as f:
        hex_str = f.read().strip()
    pubkey_bytes = bytes.fromhex(hex_str)
    if len(pubkey_bytes) != 64:
        raise ValueError(
            f"Expected 64-byte public key, got {len(pubkey_bytes)} bytes")
    # Prepend 0x04 uncompressed point prefix
    return ec.EllipticCurvePublicKey.from_encoded_point(
        ec.SECP256R1(), b'\x04' + pubkey_bytes)


def verify(data_file, pubkey_file):
    """Verify the ECDSA signature in data_file using pubkey_file."""
    with open(data_file, 'rb') as f:
        data = f.read()

    # mosquitto_sub appends a trailing newline (\n) to the MQTT payload.
    # Strip it so the 64-byte signature split is correct.
    if data and data[-1:] == b'\n':
        data = data[:-1]

    if len(data) < SIGNATURE_LEN + 1:
        print(f"ERROR: data too short ({len(data)} bytes, need at least "
              f"{SIGNATURE_LEN + 1})", file=sys.stderr)
        return False

    payload = data[:-SIGNATURE_LEN]
    sig_raw = data[-SIGNATURE_LEN:]

    # SHA-256 the payload (same as firmware sign_payload.c)
    digest = hashlib.sha256(payload).digest()

    # Convert raw R||S to DER signature
    r = int.from_bytes(sig_raw[:32], 'big')
    s = int.from_bytes(sig_raw[32:], 'big')
    der_sig = utils.encode_dss_signature(r, s)

    # Load public key and verify
    pubkey = load_pubkey(pubkey_file)
    try:
        pubkey.verify(der_sig, digest,
                      ec.ECDSA(utils.Prehashed(hashes.SHA256())))
    except Exception as e:
        print(f"ERROR: signature verification failed: {e}", file=sys.stderr)
        return False

    # Print the extracted payload for downstream grep
    sys.stdout.buffer.write(payload)
    return True


def main():
    if len(sys.argv) < 2:
        print(f"Usage: {sys.argv[0]} <data_file> [pubkey_file]",
              file=sys.stderr)
        sys.exit(1)

    data_file = sys.argv[1]
    device = os.environ.get("DEVICE_SHORTNAME", "default")
    pubkey_file = sys.argv[2] if len(sys.argv) > 2 else os.path.join(
        os.path.dirname(os.path.abspath(__file__)),
        "devices", device, ".ecdsa_pubkey")

    if not os.path.isfile(pubkey_file):
        print(f"ERROR: pubkey file not found: {pubkey_file}", file=sys.stderr)
        sys.exit(1)

    if verify(data_file, pubkey_file):
        print("\nVERIFIED", file=sys.stderr)
        sys.exit(0)
    else:
        sys.exit(1)


if __name__ == '__main__':
    main()
