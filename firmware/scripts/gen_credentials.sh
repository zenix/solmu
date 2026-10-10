#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# gen_credentials.sh — Generate random device credentials for IoT gateway auth.
#
# Usage:
#   ./gen_credentials.sh                  # print both PSK and token
#   ./gen_credentials.sh --psk            # PSK only (hex-encoded, 32 bytes)
#   ./gen_credentials.sh --token          # token only (base64, 24 chars)
#   ./gen_credentials.sh --psk --raw      # raw hex only (pipe-friendly)
#
# The PSK output is a 64-character hex string suitable for use as psk_hex
# in the ingress auth config.  It matches the format of ATECC608B slot 4
# keys from the provisioning tool.

set -euo pipefail

PSK_ONLY=false
TOKEN_ONLY=false
RAW=false

for arg in "$@"; do
    case "$arg" in
        --psk)   PSK_ONLY=true ;;
        --token) TOKEN_ONLY=true ;;
        --raw)   RAW=true ;;
        --help|-h)
            echo "Usage: $0 [--psk] [--token] [--raw]"
            echo ""
            echo "  --psk     Print PSK only (hex-encoded, 32 bytes)"
            echo "  --token   Print token only (base64, 24 chars)"
            echo "  --raw     Print raw value only (no labels, pipe-friendly)"
            exit 0
            ;;
        *)
            echo "Unknown argument: $arg" >&2
            exit 1
            ;;
    esac
done

PSK_HEX=$(openssl rand -hex 32)
TOKEN=$(openssl rand -base64 18)

if $PSK_ONLY; then
    if $RAW; then
        echo "$PSK_HEX"
    else
        echo "PSK (hex, 32 bytes): $PSK_HEX"
    fi
elif $TOKEN_ONLY; then
    if $RAW; then
        echo "$TOKEN"
    else
        echo "Token (random):      $TOKEN"
    fi
else
    echo "PSK (hex, 32 bytes): $PSK_HEX"
    echo "Token (random):      $TOKEN"
    echo ""
    echo "Use the PSK with:    \"method\": \"psk\", \"psk_hex\": \"${PSK_HEX}\""
    echo "Use the token with:  \"method\": \"token\", \"token\": \"${TOKEN}\""
fi
