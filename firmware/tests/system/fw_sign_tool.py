#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Sign firmware binaries with ECDSA P-256 for OTA verification.

Usage:
    python3 fw_sign_tool.py <firmware_file>

The private key is read from .ota_sign_privkey (PEM format) in the same
directory, or from the OTA_SIGN_PRIVKEY environment variable.

Output: base64-encoded 64-byte raw signature (R || S).
"""
import hashlib
import sys
import os
import base64

try:
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec, utils
except ImportError:
    print("Error: 'cryptography' package required. Install with: pip install cryptography",
          file=sys.stderr)
    sys.exit(1)


def load_privkey(key_file):
    """Load an ECDSA P-256 private key from PEM file."""
    with open(key_file, "rb") as f:
        return serialization.load_pem_private_key(f.read(), password=None)


def sign_file(privkey, firmware_path):
    """Hash firmware with SHA-256, sign with ECDSA P-256, return 64-byte R||S."""
    sha = hashlib.sha256()
    with open(firmware_path, "rb") as f:
        while True:
            chunk = f.read(8192)
            if not chunk:
                break
            sha.update(chunk)
    digest = sha.digest()

    # Sign the digest using ECDSA with SHA-256 (the library hashes again,
    # so we use Prehashed to avoid double-hashing).
    der_sig = privkey.sign(digest, ec.ECDSA(utils.Prehashed(hashes.SHA256())))

    # Decode DER signature to raw (r, s) integers
    r, s = utils.decode_dss_signature(der_sig)

    # Encode as fixed-size 64-byte R || S (32 bytes each, big-endian)
    raw_sig = r.to_bytes(32, byteorder="big") + s.to_bytes(32, byteorder="big")
    return base64.b64encode(raw_sig).decode("ascii")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print(f"Usage: {sys.argv[0]} <firmware_file>", file=sys.stderr)
        sys.exit(1)

    firmware_path = sys.argv[1]
    if not os.path.isfile(firmware_path):
        print(f"Error: firmware file not found: {firmware_path}", file=sys.stderr)
        sys.exit(1)

    # Check: env override → device credential dir → script dir (legacy)
    key_file = os.environ.get("OTA_SIGN_PRIVKEY", "")
    if not key_file:
        cred_dir = os.environ.get("DEVICE_CRED_DIR", "")
        if cred_dir:
            candidate = os.path.join(cred_dir, ".ota_sign_privkey")
            if os.path.isfile(candidate):
                key_file = candidate
        if not key_file:
            key_file = os.path.join(os.path.dirname(os.path.abspath(__file__)), ".ota_sign_privkey")

    if not os.path.isfile(key_file):
        print(f"Error: private key not found: {key_file}", file=sys.stderr)
        print("Create it with: openssl ecparam -genkey -name prime256v1 -noout -out .ota_sign_privkey",
              file=sys.stderr)
        sys.exit(1)

    privkey = load_privkey(key_file)
    signature = sign_file(privkey, firmware_path)
    print(signature)
