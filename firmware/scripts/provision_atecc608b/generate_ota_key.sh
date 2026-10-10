#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# generate_ota_key.sh — Generate an ECDSA P-256 private key for OTA signing,
# and extract the uncompressed 64-byte public key (X and Y coordinates)
# to flash into ATECC608B Slot 10.
#
# Run this from your device credential directory, e.g.:
#   cd tests/system/devices/custom1
#   ../../../../scripts/provision_atecc608b/generate_ota_key.sh

set -euo pipefail

OUT_KEY=".ota_sign_privkey"

echo "============================================"
echo "  OTA Signing Key Generator (Slot 10)"
echo "============================================"
echo "  Working directory: $(pwd)"

# Check if key already exists in current directory
if [[ -f "$OUT_KEY" ]]; then
    echo "  Found existing OTA signing key: $OUT_KEY"
else
    echo "  Generating new ECDSA P-256 private key..."
    openssl ecparam -name prime256v1 -genkey -noout -out "$OUT_KEY" 2>/dev/null
    echo "  Saved to: $(pwd)/$OUT_KEY"
fi

# Extract public key in uncompressed form (04 + 32-byte X + 32-byte Y)
TMPDIR=$(mktemp -d)
trap 'rm -rf "$TMPDIR"' EXIT

openssl ec -in "$OUT_KEY" -pubout -outform DER 2>/dev/null > "$TMPDIR/pubkey.der"

# In a DER-encoded SubjectPublicKeyInfo for prime256v1, the uncompressed
# 65-byte public key string is at the very end. The last 64 bytes are X and Y.
tail -c 64 "$TMPDIR/pubkey.der" > "$TMPDIR/raw_xy.bin"

HEX_XY=$(xxd -p -c 64 "$TMPDIR/raw_xy.bin")

echo ""
echo "============================================"
echo "  Public Key for ATECC608B Slot 10"
echo "============================================"
echo "Paste this string into the serial monitor when prompted by step8_write_ota_key:"
echo ""
echo "$HEX_XY"
echo ""
