#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# gen_slot8_cert.sh — Generate a device cert for ATECC608B slot 8
#                     using the slot 0 public key (opaque signing).
#
# The cert's public key matches ATECC slot 0 (the identity key whose private
# key never leaves the chip).  During mTLS, the ATECC signs the TLS handshake
# via atca_mbedtls_pk_init() while the cert from slot 8 proves identity.
#
# Creates:
#   out/slot8_cert_hex.txt       — DER cert as single-line hex (paste into step7)
#   out/slot8_certs/             — intermediate CA/cert files
#
# Requires:
#   tests/system/.atecc_slot0_pubkey — two lines: X=<hex> and Y=<hex> (from step4/step6)
#
# Usage:
#   ./gen_slot8_cert.sh
#   # Then: flash_step.sh 7, at HEX> prompt:
#   #   cat out/slot8_cert_hex.txt > /dev/ttyACM0
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TEST_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
OUT_DIR="${SCRIPT_DIR}/out"
mkdir -p "$OUT_DIR"

CERT_DIR="${OUT_DIR}/slot8_certs"
mkdir -p "$CERT_DIR"

DEVICE_SHORTNAME="${DEVICE_SHORTNAME:-default}"
DEVICE_CRED_DIR="${TEST_DIR}/devices/${DEVICE_SHORTNAME}"
PUBKEY_FILE="${DEVICE_CRED_DIR}/.atecc_slot0_pubkey"

# ── Read slot 0 public key ──────────────────────────────────────────────
if [ ! -f "$PUBKEY_FILE" ]; then
    echo "ERROR: $PUBKEY_FILE not found." >&2
    echo "" >&2
    echo "Create it with the X/Y from provisioning step4 or step6 output:" >&2
    echo "  echo 'X=0397629411B339F2E2B1E9C5E83BECCC04BBDD977ADCBC926F45F6287128E1D1' > $PUBKEY_FILE" >&2
    echo "  echo 'Y=AA4D553948904FD1EABD62DA62484A34BE3B3B2CFC45BBA2C98BE7EBFF2E3456' >> $PUBKEY_FILE" >&2
    echo "" >&2
    echo "Or set DEVICE_SHORTNAME to select the device: DEVICE_SHORTNAME=mydev $0" >&2
    exit 1
fi

X_HEX=$(grep '^X=' "$PUBKEY_FILE" | cut -d= -f2 | tr -d '[:space:]' | tr '[:lower:]' '[:upper:]')
Y_HEX=$(grep '^Y=' "$PUBKEY_FILE" | cut -d= -f2 | tr -d '[:space:]' | tr '[:lower:]' '[:upper:]')

if [ ${#X_HEX} -ne 64 ] || [ ${#Y_HEX} -ne 64 ]; then
    echo "ERROR: X and Y must each be 32 bytes (64 hex chars)." >&2
    echo "  Got X=${#X_HEX} chars, Y=${#Y_HEX} chars" >&2
    exit 1
fi
echo "  Slot 0 public key:"
echo "    X: $X_HEX"
echo "    Y: $Y_HEX"

# ── Build SubjectPublicKeyInfo DER ──────────────────────────────────────
# EC P-256 uncompressed point: 04 || X(32) || Y(32) = 65 bytes
# Wrapped in BIT STRING (03 42 00) + AlgorithmIdentifier SEQUENCE.
# Fixed DER prefix for P-256 SubjectPublicKeyInfo:
#   30 59        SEQUENCE (89 bytes)
#   30 13        SEQUENCE (19 bytes) — AlgorithmIdentifier
#   06 07 2a 86 48 ce 3d 02 01   OID ecPublicKey (1.2.840.10045.2.1)
#   06 08 2a 86 48 ce 3d 03 01 07 OID prime256v1 (1.2.840.10045.3.1.7)
#   03 42 00     BIT STRING (66 bytes, 0 unused bits)
#   04           uncompressed point
SPKI_PREFIX="3059301306072a8648ce3d020106082a8648ce3d03010703420004"

SPKI_HEX="${SPKI_PREFIX}${X_HEX}${Y_HEX}"

echo "=== Building EC public key from slot 0 coordinates ==="
echo "$SPKI_HEX" | xxd -r -p > "${CERT_DIR}/slot0_pub.der"
# Convert DER to PEM
{
    echo "-----BEGIN PUBLIC KEY-----"
    openssl base64 -in "${CERT_DIR}/slot0_pub.der"
    echo "-----END PUBLIC KEY-----"
} > "${CERT_DIR}/slot0_pub.pem"

# Verify the key parses correctly
openssl pkey -pubin -in "${CERT_DIR}/slot0_pub.pem" -text -noout > /dev/null 2>&1 \
    || { echo "ERROR: Generated public key PEM is invalid" >&2; exit 1; }
echo "  Public key PEM verified OK"

# ── Persistent mock CA (shared with gen_mock_certs in common.sh) ────────
# Store the CA in tests/system/ so it survives repo cleans and both
# gen_slot8_cert.sh and the mock servers use the same CA.
PERSISTENT_CA_KEY="${TEST_DIR}/.mock_ca.key"
PERSISTENT_CA_CRT="${TEST_DIR}/.mock_ca.crt"

if [ -f "$PERSISTENT_CA_KEY" ] && [ -f "$PERSISTENT_CA_CRT" ]; then
    echo "=== Reusing persistent mock CA ==="
else
    echo "=== Generating persistent mock CA ==="
    openssl ecparam -genkey -name prime256v1 -noout -out "$PERSISTENT_CA_KEY"
    openssl req -new -x509 \
        -key "$PERSISTENT_CA_KEY" \
        -out "$PERSISTENT_CA_CRT" \
        -days 3650 -subj "/CN=MockCA"
fi
# Also copy into CERT_DIR for local reference
cp "$PERSISTENT_CA_KEY" "${CERT_DIR}/mock_ca.key"
cp "$PERSISTENT_CA_CRT" "${CERT_DIR}/mock_ca.crt"

# ── Create cert with slot 0's public key ────────────────────────────────
# openssl x509 -req -force_pubkey replaces the CSR's public key with the
# one from the specified file.  We use a throwaway key for the CSR signature
# (the CSR signature is not used in the final cert).
echo "=== Creating device cert (slot 0 public key, signed by mock CA) ==="
openssl ecparam -genkey -name prime256v1 -noout -out "${CERT_DIR}/throwaway.key"
openssl req -new \
    -key "${CERT_DIR}/throwaway.key" \
    -out "${CERT_DIR}/throwaway.csr" \
    -subj "/CN=test-device"
openssl x509 -req \
    -in "${CERT_DIR}/throwaway.csr" \
    -CA "${CERT_DIR}/mock_ca.crt" \
    -CAkey "${CERT_DIR}/mock_ca.key" \
    -CAcreateserial \
    -force_pubkey "${CERT_DIR}/slot0_pub.pem" \
    -out "${CERT_DIR}/device_slot0.crt" \
    -days 365 -sha256

# Verify the cert has the correct public key
echo "=== Verifying cert public key matches slot 0 ==="
CERT_PUBKEY=$(openssl x509 -in "${CERT_DIR}/device_slot0.crt" -pubkey -noout 2>/dev/null)
FILE_PUBKEY=$(cat "${CERT_DIR}/slot0_pub.pem")
if [ "$CERT_PUBKEY" != "$FILE_PUBKEY" ]; then
    echo "ERROR: Cert public key does not match slot 0 public key!" >&2
    exit 1
fi
echo "  Public key in cert matches slot 0 — OK"

# ── Convert to DER hex ──────────────────────────────────────────────────
echo "=== Converting to DER hex (single line) ==="
openssl x509 -in "${CERT_DIR}/device_slot0.crt" -outform der \
    | xxd -p | tr -d '\n' > "${OUT_DIR}/slot8_cert_hex.txt"

DER_SIZE=$(wc -c < "${OUT_DIR}/slot8_cert_hex.txt")
DER_BYTES=$((DER_SIZE / 2))
echo "  DER cert size: ${DER_BYTES} bytes (max 416)"

if [ "$DER_BYTES" -gt 416 ]; then
    echo "ERROR: cert too large for slot 8 (${DER_BYTES} > 416)" >&2
    exit 1
fi

# ── Clean up throwaway key ──────────────────────────────────────────────
rm -f "${CERT_DIR}/throwaway.key" "${CERT_DIR}/throwaway.csr"

echo ""
echo "Done. Files created:"
echo "  ${OUT_DIR}/slot8_cert_hex.txt              — DER hex to write to slot 8"
echo "  ${CERT_DIR}/device_slot0.crt        — device cert PEM (for reference)"
echo "  ${CERT_DIR}/mock_ca.crt             — mock CA cert PEM"
echo ""
echo "The cert's public key matches ATECC slot 0. No private key file is"
echo "needed — the ATECC signs TLS handshakes internally via slot 0."
echo ""
echo "Next: flash step7_write_cert, then at HEX> prompt run:"
echo "  cat ${OUT_DIR}/slot8_cert_hex.txt > /dev/ttyACM0"
