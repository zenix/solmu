#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# generate_device_cert.sh — Generate a device certificate for ATECC608B slot 8.
#
# The ATECC private key never leaves the chip, so this script creates a
# certificate that binds the chip's public key (from step 4/6 output)
# to a device identity, signed by your CA.
#
# Usage:
#   ./generate_device_cert.sh                          # interactive prompts
#   ./generate_device_cert.sh --pubkey-x <X> --pubkey-y <Y>
#   ./generate_device_cert.sh --pubkey-x <X> --pubkey-y <Y> \
#       --ca-cert ca.pem --ca-key ca_key.pem           # use existing CA
#
# Output:
#   certs/device_cert.der    — DER certificate (for slot 8)
#   certs/device_cert.pem    — PEM certificate (for reference)
#   certs/device_cert.hex    — hex string ready to paste into step 7
#   certs/ca_cert.pem        — CA certificate (generated if not provided)
#   certs/ca_key.pem         — CA private key (generated if not provided)

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CERT_DIR="$SCRIPT_DIR/certs"

# Defaults
PUBKEY_X=""
PUBKEY_Y=""
CA_CERT=""
CA_KEY=""
DEVICE_CN=""
VALIDITY_DAYS=3650
CA_CN="IoTGW Device CA"

# ── Parse arguments ──────────────────────────────────────────────────
usage() {
    cat <<EOF
Usage: $(basename "$0") [OPTIONS]

Options:
  --pubkey-x HEX       Slot 0 public key X coordinate (64 hex chars)
  --pubkey-y HEX       Slot 0 public key Y coordinate (64 hex chars)
  --ca-cert FILE       Path to existing CA certificate (PEM)
  --ca-key FILE        Path to existing CA private key (PEM)
  --cn NAME            Device common name (default: ATECC serial from key)
  --days N             Certificate validity in days (default: 3650)
  -h, --help           Show this help

If --ca-cert and --ca-key are not provided, a new self-signed CA is generated.
If --pubkey-x/y are not provided, you will be prompted to paste them.
EOF
    exit 0
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --pubkey-x) PUBKEY_X="$2"; shift 2 ;;
        --pubkey-y) PUBKEY_Y="$2"; shift 2 ;;
        --ca-cert)  CA_CERT="$2"; shift 2 ;;
        --ca-key)   CA_KEY="$2"; shift 2 ;;
        --cn)       DEVICE_CN="$2"; shift 2 ;;
        --days)     VALIDITY_DAYS="$2"; shift 2 ;;
        -h|--help)  usage ;;
        *) echo "Unknown option: $1"; usage ;;
    esac
done

# ── Validate dependencies ───────────────────────────────────────────
for cmd in openssl xxd; do
    if ! command -v "$cmd" &>/dev/null; then
        echo "ERROR: $cmd is required but not found." >&2
        exit 1
    fi
done

# ── Prompt for public key if not provided ────────────────────────────
strip_spaces() { echo "$1" | tr -d ' \t\n\r'; }

if [[ -z "$PUBKEY_X" ]] && [[ -z "$PUBKEY_Y" ]] && [[ -f ".atecc_slot0_pubkey" ]]; then
    echo "  Found .atecc_slot0_pubkey in current directory, auto-loading keys..."
    PUBKEY_X=$(grep -E "^X=" .atecc_slot0_pubkey | cut -d= -f2 | tr -d ' \t\n\r')
    PUBKEY_Y=$(grep -E "^Y=" .atecc_slot0_pubkey | cut -d= -f2 | tr -d ' \t\n\r')
fi

if [[ -z "$PUBKEY_X" ]]; then
    echo ""
    echo "Paste the slot 0 public key X coordinate (64 hex chars)."
    echo "  (from step 4 or step 6 output)"
    echo -n "  X: "
    read -r PUBKEY_X
fi

if [[ -z "$PUBKEY_Y" ]]; then
    echo -n "  Y: "
    read -r PUBKEY_Y
fi

PUBKEY_X=$(strip_spaces "$PUBKEY_X")
PUBKEY_Y=$(strip_spaces "$PUBKEY_Y")

# Validate hex length
if [[ ${#PUBKEY_X} -ne 64 ]]; then
    echo "ERROR: X coordinate must be 64 hex characters (got ${#PUBKEY_X})." >&2
    exit 1
fi
if [[ ${#PUBKEY_Y} -ne 64 ]]; then
    echo "ERROR: Y coordinate must be 64 hex characters (got ${#PUBKEY_Y})." >&2
    exit 1
fi

# ── Setup output directory ──────────────────────────────────────────
mkdir -p "$CERT_DIR"

echo ""
echo "============================================"
echo "  Device Certificate Generator"
echo "============================================"
echo "  Public key X: ${PUBKEY_X:0:16}...${PUBKEY_X:48}"
echo "  Public key Y: ${PUBKEY_Y:0:16}...${PUBKEY_Y:48}"
echo ""

# ── Create device public key PEM ─────────────────────────────────────
# EC P-256 SubjectPublicKeyInfo DER header (constant for P-256 uncompressed)
# 3059301306072a8648ce3d020106082a8648ce3d030107034200 04 <X> <Y>
SPKI_HEX="3059301306072a8648ce3d020106082a8648ce3d03010703420004${PUBKEY_X}${PUBKEY_Y}"

echo "$SPKI_HEX" | xxd -r -p > "$CERT_DIR/device_pub.der"
openssl pkey -pubin -inform DER -in "$CERT_DIR/device_pub.der" \
    -out "$CERT_DIR/device_pub.pem" 2>/dev/null

echo "  Device public key:  certs/device_pub.pem"

# ── CA certificate ──────────────────────────────────────────────────
if [[ -n "$CA_CERT" && -n "$CA_KEY" ]]; then
    echo "  Using existing CA:  $CA_CERT"
    cp "$CA_CERT" "$CERT_DIR/ca_cert.pem"
    cp "$CA_KEY" "$CERT_DIR/ca_key.pem"
else
    if [[ -f "$CERT_DIR/ca_cert.pem" && -f "$CERT_DIR/ca_key.pem" ]]; then
        echo "  Reusing existing CA: certs/ca_cert.pem"
    else
        echo "  Generating new CA key pair..."
        openssl ecparam -genkey -name prime256v1 -noout \
            -out "$CERT_DIR/ca_key.pem" 2>/dev/null
        openssl req -new -x509 -key "$CERT_DIR/ca_key.pem" \
            -out "$CERT_DIR/ca_cert.pem" \
            -days "$VALIDITY_DAYS" \
            -subj "/CN=${CA_CN}" 2>/dev/null
        echo "  Generated new CA:   certs/ca_cert.pem"
    fi
fi

# ── Device CN ───────────────────────────────────────────────────────
if [[ -z "$DEVICE_CN" ]]; then
    # Use first 8 bytes of public key X as a short device ID
    DEVICE_CN="iotgw-${PUBKEY_X:0:12}"
fi

# ── Generate device certificate ─────────────────────────────────────
# Since the private key is on the ATECC, we can't do a normal CSR.
# Instead, create a minimal CSR with a throwaway key, then use
# -force_pubkey to inject the real ATECC public key.

TMPDIR=$(mktemp -d)
trap 'rm -rf "$TMPDIR"' EXIT

# Throwaway key just for CSR signing (discarded immediately)
openssl ecparam -genkey -name prime256v1 -noout \
    -out "$TMPDIR/throwaway.pem" 2>/dev/null

openssl req -new -key "$TMPDIR/throwaway.pem" \
    -out "$TMPDIR/device.csr" \
    -subj "/CN=${DEVICE_CN}" 2>/dev/null

# Sign with CA, replacing the CSR's public key with the real ATECC key
openssl x509 -req \
    -in "$TMPDIR/device.csr" \
    -CA "$CERT_DIR/ca_cert.pem" \
    -CAkey "$CERT_DIR/ca_key.pem" \
    -CAcreateserial \
    -force_pubkey "$CERT_DIR/device_pub.pem" \
    -days "$VALIDITY_DAYS" \
    -out "$CERT_DIR/device_cert.pem" 2>/dev/null

# Convert to DER
openssl x509 -in "$CERT_DIR/device_cert.pem" -outform DER \
    -out "$CERT_DIR/device_cert.der"

# Generate hex string for step 7
xxd -p "$CERT_DIR/device_cert.der" | tr -d '\n' > "$CERT_DIR/device_cert.hex"

# ── Summary ──────────────────────────────────────────────────────────
DER_SIZE=$(wc -c < "$CERT_DIR/device_cert.der")
HEX_CONTENT=$(cat "$CERT_DIR/device_cert.hex")

echo ""
echo "  Device CN:          $DEVICE_CN"
echo "  Validity:           $VALIDITY_DAYS days"
echo "  DER size:           $DER_SIZE bytes (max 416 for slot 8)"
echo ""

if [[ $DER_SIZE -gt 416 ]]; then
    echo "  WARNING: Certificate is too large for slot 8!"
    echo "  Consider using a shorter CN or fewer extensions."
    exit 1
fi

echo "  Output files:"
echo "    certs/device_cert.pem  — PEM certificate"
echo "    certs/device_cert.der  — DER certificate"
echo "    certs/device_cert.hex  — hex string for step 7"
echo "    certs/ca_cert.pem      — CA certificate"
echo ""
echo "============================================"
echo "  Hex string for step 7 (paste at HEX> prompt):"
echo "============================================"
echo ""
echo "$HEX_CONTENT"
echo ""
echo "============================================"
echo "  Certificate details:"
echo "============================================"
openssl x509 -in "$CERT_DIR/device_cert.pem" -noout \
    -subject -issuer -dates -serial 2>/dev/null | sed 's/^/  /'
echo ""
